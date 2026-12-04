CREATE SCHEMA IF NOT EXISTS booking;
CREATE TABLE IF NOT EXISTS booking.rooms (
    id BIGINT PRIMARY KEY,
    name TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS booking.bookings (
    id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    room_id BIGINT NOT NULL REFERENCES booking.rooms(id),
    starts_at TIMESTAMPTZ NOT NULL,
    UNIQUE (room_id, starts_at),
    CHECK (EXTRACT(MINUTE FROM starts_at AT TIME ZONE 'UTC') IN (0, 30)
           AND EXTRACT(SECOND FROM starts_at AT TIME ZONE 'UTC') = 0)
);
INSERT INTO booking.rooms (id, name) VALUES (1, 'Neva'), (2, 'Volga')
ON CONFLICT (id) DO NOTHING;
