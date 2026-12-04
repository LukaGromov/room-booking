INSERT INTO booking.rooms (id, name) VALUES (1, 'Neva'), (2, 'Volga')
ON CONFLICT (id) DO NOTHING;
