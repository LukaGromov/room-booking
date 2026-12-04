#include <booking_api.hpp>

#include <charconv>
#include <chrono>
#include <cstdint>
#include <stdexcept>

#include <userver/components/component.hpp>
#include <userver/formats/json.hpp>
#include <userver/storages/postgres/component.hpp>

namespace room_booking {
namespace {
using userver::storages::postgres::ClusterHostType;

std::int64_t ParseId(const std::string& value) {
    std::int64_t id{};
    const auto [end, error] =
        std::from_chars(value.data(), value.data() + value.size(), id);
    if (error != std::errc{} || end != value.data() + value.size() || id <= 0) {
        throw std::invalid_argument("ID must be a positive integer");
    }
    return id;
}

bool ValidDate(std::string_view date) {
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') return false;
    for (std::size_t i = 0; i < date.size(); ++i) {
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return false;
    }
    const auto number = [](std::string_view part) {
        int result{};
        std::from_chars(part.data(), part.data() + part.size(), result);
        return result;
    };
    const auto year = number(date.substr(0, 4));
    return year >= 2000 && year <= 9999 &&
           std::chrono::year_month_day{std::chrono::year{year},
                                       std::chrono::month{static_cast<unsigned>(
                                           number(date.substr(5, 2)))},
                                       std::chrono::day{static_cast<unsigned>(
                                           number(date.substr(8, 2)))}}
               .ok();
}

std::string Error(const userver::server::http::HttpRequest& request,
                  userver::server::http::HttpStatus status,
                  const std::string& message) {
    request.GetHttpResponse().SetStatus(status);
    userver::formats::json::ValueBuilder body;
    body["error"] = message;
    return userver::formats::json::ToString(body.ExtractValue());
}
}  // namespace

BookingApi::BookingApi(const userver::components::ComponentConfig& config,
                       const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      cluster_(
          context.FindComponent<userver::components::Postgres>("postgres-db-1")
              .GetCluster()) {}

std::string BookingApi::HandleRequestThrow(
    const userver::server::http::HttpRequest& request,
    userver::server::request::RequestContext&) const {
    request.GetHttpResponse().SetContentType("application/json");
    if (request.GetRequestPath() == "/rooms") {
        const auto result =
            cluster_->Execute(ClusterHostType::kMaster,
                              "SELECT json_build_object('rooms', "
                              "COALESCE(json_agg(r ORDER BY r.id), "
                              "'[]'::json))::text "
                              "FROM booking.rooms r");
        return result.AsSingleRow<std::string>();
    }

    std::int64_t id{};
    std::string starts_at;
    std::string date;
    const bool create = request.GetMethodStr() == "POST";
    const bool cancel = request.GetMethodStr() == "DELETE";
    try {
        if (create) {
            const auto body =
                userver::formats::json::FromString(request.RequestBody());
            id = body["room_id"].As<std::int64_t>();
            starts_at = body["starts_at"].As<std::string>();
            if (id <= 0 || starts_at.size() != 20 ||
                !ValidDate(std::string_view(starts_at).substr(0, 10)) ||
                starts_at[10] != 'T' || starts_at[13] != ':' ||
                starts_at.substr(16) != ":00Z" ||
                (starts_at.substr(14, 2) != "00" &&
                 starts_at.substr(14, 2) != "30") ||
                starts_at[11] < '0' || starts_at[11] > '2' ||
                starts_at[12] < '0' || starts_at[12] > '9' ||
                starts_at.substr(11, 2) > "23") {
                throw std::invalid_argument(
                    "Use a positive room_id and UTC starts_at "
                    "YYYY-MM-DDTHH:00:00Z or "
                    "YYYY-MM-DDTHH:30:00Z");
            }
        } else if (cancel) {
            id = ParseId(request.GetPathArg("id"));
        } else {
            id = ParseId(request.GetPathArg("room_id"));
            date = request.GetArg("date");
            if (!ValidDate(date))
                throw std::invalid_argument(
                    "date must be a valid YYYY-MM-DD date (2000-9999)");
        }
    } catch (const std::exception&) {
        return Error(request, userver::server::http::HttpStatus::kBadRequest,
                     "Invalid request parameters or JSON");
    }

    if (cancel) {
        const auto result = cluster_->Execute(
            ClusterHostType::kMaster,
            "DELETE FROM booking.bookings WHERE id = $1 RETURNING id", id);
        if (result.IsEmpty())
            return Error(request, userver::server::http::HttpStatus::kNotFound,
                         "Booking not found");
        request.GetHttpResponse().SetStatus(
            userver::server::http::HttpStatus::kNoContent);
        return {};
    }

    const auto room =
        cluster_->Execute(ClusterHostType::kMaster,
                          "SELECT id FROM booking.rooms WHERE id = $1", id);
    if (room.IsEmpty())
        return Error(request, userver::server::http::HttpStatus::kNotFound,
                     "Room not found");

    if (create) {
        const auto result = cluster_->Execute(
            ClusterHostType::kMaster,
            "INSERT INTO booking.bookings(room_id, starts_at) "
            "VALUES($1, $2::text::timestamptz) "
            "ON CONFLICT (room_id, starts_at) DO NOTHING "
            "RETURNING json_build_object('id', id, 'room_id', "
            "room_id, 'starts_at', "
            "to_char(starts_at AT TIME ZONE 'UTC', "
            "'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'))::text",
            id, starts_at);
        if (result.IsEmpty())
            return Error(request, userver::server::http::HttpStatus::kConflict,
                         "Slot is already booked");
        request.GetHttpResponse().SetStatus(
            userver::server::http::HttpStatus::kCreated);
        return result.AsSingleRow<std::string>();
    }

    const auto result = cluster_->Execute(
        ClusterHostType::kMaster,
        "SELECT json_build_object('room_id', $1::bigint, 'date', $2::text, "
        "'slots', "
        "COALESCE(json_agg(to_char(s.slot AT TIME ZONE 'UTC', "
        "'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') ORDER BY s.slot), "
        "'[]'::json))::text "
        "FROM generate_series($2::text::date::timestamp AT TIME ZONE 'UTC', "
        "($2::text::date + 1)::timestamp AT TIME ZONE 'UTC' - interval '30 "
        "minutes', "
        "interval '30 minutes') s(slot) "
        "WHERE NOT EXISTS (SELECT 1 FROM booking.bookings b WHERE b.room_id = "
        "$1 "
        "AND b.starts_at = s.slot)",
        id, date);
    return result.AsSingleRow<std::string>();
}
}  // namespace room_booking
