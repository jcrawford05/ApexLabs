# OpenF1 fixtures

Copied unchanged from `database/tools/openf1_cache/` (`*_car_data.json`,
`*_laps.json`, `*_session.json`) and `database/data/tracks/` (`*_track.json`,
renamed from `<circuit>.json`). Source: the OpenF1 API, 2024 qualifying at
Monza, Silverstone and Monaco. `car_data` holds one driver's fastest lap,
sampled about every 0.24 s. Used by `tests/validation/` only.
