# room-booking

HTTP-сервис бронирования переговорных на C++20, userver 3.2 и PostgreSQL.

Сервис показывает свободные получасовые слоты, создаёт и отменяет бронирования. Конкурентные запросы на один слот обрабатываются с помощью ограничения уникальности PostgreSQL и `INSERT ... ON CONFLICT DO NOTHING RETURNING`. Один запрос создаёт бронь, остальные получают `409 Conflict`.


## Возможности

- REST API со списком комнат, просмотром свободных слотов, созданием и отменой брони.
- Хранение данных в PostgreSQL, внешний ключ и ограничения времени слота.
- Проверка JSON, идентификаторов и календарных дат.
- Интеграционные тесты полного сценария и конкурирующих запросов.
- Воспроизводимая среда разработки через Dev Containers.

## Условия и ограничения

- Две комнаты создаются при подготовке базы, `1` — Neva, `2` — Volga.
- Бронь занимает 30 минут. Начало слота приходится на `:00` или `:30`.
- Время передаётся в UTC в формате `YYYY-MM-DDTHH:MM:00Z`, даты поддерживаются с 2000 по 9999 год.
- Доступны все 48 слотов суток, включая прошлые даты.
- Пара `(room_id, starts_at)` уникальна в базе данных.
- Отмена удаляет бронь и освобождает слот. Повторная отмена возвращает `404`.
- Первая версия имеет публичный API. Пользователи, авторизация и проверка владельца брони пока отсутствуют.

## Запуск

Команды выполняются из корня проекта в терминале macOS или Linux.

**С Docker**

Понадобится работающая Docker-совместимая среда с командой `docker`. Откройте контейнер с готовыми зависимостями:

```sh
docker run --rm -it --init --platform linux/amd64 --user root \
  -p 127.0.0.1:8080:8080 \
  --mount "type=bind,source=$PWD,target=/workspace,readonly" \
  --mount type=volume,source=room-booking-cli-build,target=/build \
  ghcr.io/userver-framework/ubuntu-22.04-userver-pg-dev:v3.2 \
  bash -lc 'chown user:user /build && exec sudo -u user env USERVER_ENABLE_STACK_USAGE_MONITOR=0 bash'
```

Внутри контейнера соберите и запустите сервис:

```sh
cd /workspace
cmake --preset debug -B /build
cmake --build /build -j 2
PYTEST_ADDOPTS=--service-port=8080 cmake --build /build --target start-room_booking
```

Сборка сохраняется в Docker-томе. База этого демонстрационного запуска временная.

**Без Docker**

Установите компилятор C++20, CMake 3.21+, Ninja, Python с `venv`, PostgreSQL с серверными утилитами в `PATH` и зависимости userver 3.2 для `core` и `postgresql`. Пакеты и дополнительные флаги сборки для своей ОС найдёте в [инструкции userver](https://userver.tech/docs/v3.2/de/db9/md_en_2userver_2build_2dependencies.html).

```sh
cmake -S . -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DUSERVER_FEATURE_POSTGRESQL=ON
cmake --build build-native -j 2
PYTEST_ADDOPTS=--service-port=8080 \
  cmake --build build-native --target start-room_booking
```

CMake загрузит userver 3.2, если он ещё не установлен. Testsuite подготовит временную PostgreSQL для демонстрационного запуска. Запускайте его от обычного пользователя.

После старта API доступен на порту 8080. 

Для сохранения данных используйте отдельную PostgreSQL. Задайте `DB_CONNECTION` со строкой подключения к существующей базе, примените схему и запустите собранный сервер:

```sh
psql "$DB_CONNECTION" -v ON_ERROR_STOP=1 -f postgresql/schemas/db_1.sql
./build-native/room_booking --config configs/static_config.yaml \
  --config_vars configs/config_vars.yaml
```

## API

| Метод | URL | Результат |
|---|---|---|
| GET | `/ping` | `200`, проверка работоспособности процесса |
| GET | `/rooms` | `200`, список комнат |
| GET | `/rooms/{room_id}/slots?date=2030-01-15` | `200`, свободные слоты в UTC |
| POST | `/bookings` | `201`, созданная бронь |
| DELETE | `/bookings/{id}` | `204`, отмена брони |

Некорректные данные дают `400`, отсутствующая комната или бронь — `404`, занятый слот — `409`. Ошибки проверки данных и бизнес-правил возвращаются как `{"error":"..."}`.

```bash
curl http://localhost:8080/rooms
curl 'http://localhost:8080/rooms/1/slots?date=2030-01-15'
curl -i -X POST http://localhost:8080/bookings \
  -H 'Content-Type: application/json' \
  -d '{"room_id":1,"starts_at":"2030-01-15T10:00:00Z"}'
# Подставьте id из ответа создания брони.
curl -i -X DELETE http://localhost:8080/bookings/1
```

Пример ответа создания брони:

```json
{"id":1,"room_id":1,"starts_at":"2030-01-15T10:00:00Z"}
```

## Проверка

Перед тестами остановите демонстрационный запуск `make start-debug` через `Ctrl+C`, поскольку testsuite использует общую локальную тестовую БД. Затем выполните `ctest --test-dir build-native --output-on-failure` для нативной сборки или `ctest --test-dir /build --output-on-failure` в контейнере. Testsuite поднимает PostgreSQL и сервис и очищает данные между тестами. В набор входят полный цикл бронирования, проверка некорректных запросов, независимость комнат и десять одновременных запросов на один слот. Тест конкурентного доступа проверяет один ответ `201`, девять ответов `409` и одну запись в базе.

## Где читать код

- `src/booking_api.hpp` и `src/booking_api.cpp` — HTTP-обработчик, проверка входных данных и SQL. Один класс зарегистрирован для четырёх маршрутов.
- `src/main.cpp` — регистрация компонентов userver.
- `configs/static_config.yaml` — маршруты, потоки и подключение к БД.
- `postgresql/schemas/db_1.sql` — таблицы, ограничения и начальные комнаты.
- `postgresql/data/pg_db_1.sql` — начальные комнаты, восстанавливаемые testsuite после очистки таблиц.
- `tests/test_bookings.py` — полный цикл бронирования, ошибки ввода и десять параллельных попыток занять один слот.

## Лицензия

Проект распространяется под [Apache License 2.0](LICENSE).

В основе проекта — шаблон [userver 3.2](https://github.com/userver-framework/userver/tree/v3.2/service_template), Copyright 2022 YANDEX LLC. Исходное уведомление сохранено в `LICENSE`.

По сравнению с шаблоном изменены сборка, конфигурация сервиса и среды разработки, форматирование, схема PostgreSQL, подготовка тестовой БД и документация. Учебные обработчики заменены API бронирования с интеграционными тестами.
