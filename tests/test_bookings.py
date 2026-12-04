import asyncio

import pytest


SLOT = '2030-01-15T10:00:00Z'


async def test_booking_lifecycle(service_client):
    rooms = await service_client.get('/rooms')
    assert rooms.status == 200
    assert [room['id'] for room in rooms.json()['rooms']] == [1, 2]

    before = await service_client.get('/rooms/1/slots', params={'date': '2030-01-15'})
    assert before.status == 200
    assert len(before.json()['slots']) == 48
    assert SLOT in before.json()['slots']

    created = await service_client.post('/bookings', json={'room_id': 1, 'starts_at': SLOT})
    assert created.status == 201
    booking = created.json()
    assert booking['starts_at'] == SLOT
    assert booking['room_id'] == 1

    occupied = await service_client.get('/rooms/1/slots', params={'date': '2030-01-15'})
    assert len(occupied.json()['slots']) == 47
    assert SLOT not in occupied.json()['slots']

    cancelled = await service_client.delete(f"/bookings/{booking['id']}")
    assert cancelled.status == 204
    repeated = await service_client.delete(f"/bookings/{booking['id']}")
    assert repeated.status == 404
    after = await service_client.get('/rooms/1/slots', params={'date': '2030-01-15'})
    assert SLOT in after.json()['slots']


async def test_concurrent_booking(service_client, pgsql):
    responses = await asyncio.gather(*[
        service_client.post('/bookings', json={'room_id': 1, 'starts_at': SLOT})
        for _ in range(10)
    ])
    assert sorted(response.status for response in responses) == [201] + [409] * 9
    cursor = pgsql['db_1'].cursor()
    cursor.execute('SELECT count(*) FROM booking.bookings')
    assert cursor.fetchone()[0] == 1


@pytest.mark.parametrize('starts_at', [
    '2030-01-15T10:15:00Z', '2030-01-15T24:00:00Z',
    '2030-02-30T10:00:00Z', '2030-01-15T10:00:01Z',
    '2030-01-15T10:00:00+03:00', '',
])
async def test_invalid_time(service_client, starts_at):
    response = await service_client.post('/bookings', json={'room_id': 1, 'starts_at': starts_at})
    assert response.status == 400


async def test_invalid_input(service_client):
    for body in ['{', '{}', '{"room_id":"1","starts_at":"2030-01-15T10:00:00Z"}']:
        response = await service_client.post('/bookings', data=body)
        assert response.status == 400
    for url in ['/rooms/no/slots?date=2030-01-15', '/rooms/1/slots?date=2030-02-30',
                '/rooms/1/slots', '/bookings/0']:
        response = await (service_client.delete(url) if url.startswith('/bookings')
                          else service_client.get(url))
        assert response.status == 400


async def test_missing_room_and_separate_rooms(service_client):
    missing = await service_client.post('/bookings', json={'room_id': 999, 'starts_at': SLOT})
    assert missing.status == 404
    slots = await service_client.get('/rooms/999/slots', params={'date': '2030-01-15'})
    assert slots.status == 404
    for room_id in [1, 2]:
        response = await service_client.post('/bookings', json={'room_id': room_id, 'starts_at': SLOT})
        assert response.status == 201


async def test_health_and_removed_examples(service_client):
    response = await service_client.get('/ping')
    assert response.status == 200
    for path in ['/hello', '/hello-postgres']:
        response = await service_client.get(path)
        assert response.status == 404


@pytest.mark.parametrize('slot', ['2028-02-29T00:00:00Z', '9999-12-31T23:30:00Z'])
async def test_calendar_boundaries(service_client, slot):
    response = await service_client.post('/bookings', json={'room_id': 1, 'starts_at': slot})
    assert response.status == 201
    response = await service_client.get('/rooms/1/slots', params={'date': slot[:10]})
    assert response.status == 200
    assert len(response.json()['slots']) == 47
    assert slot not in response.json()['slots']
