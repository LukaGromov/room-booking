#pragma once

#include <userver/server/handlers/http_handler_base.hpp>
#include <userver/storages/postgres/cluster.hpp>

namespace room_booking {

class BookingApi final : public userver::server::handlers::HttpHandlerBase {
public:
    static constexpr std::string_view kName = "handler-bookings";
    BookingApi(const userver::components::ComponentConfig&,
               const userver::components::ComponentContext&);
    std::string HandleRequestThrow(
        const userver::server::http::HttpRequest&,
        userver::server::request::RequestContext&) const override;

private:
    userver::storages::postgres::ClusterPtr cluster_;
};

}  // namespace room_booking
