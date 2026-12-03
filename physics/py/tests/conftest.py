from dataclasses import replace
from pathlib import Path

import pytest

from apexphys import aero
from apexphys.params import default_environment, load_car, load_physics_data

REPO_ROOT = Path(__file__).resolve().parents[3]
SAMPLE_CAR = REPO_ROOT / "database" / "data" / "sample_vehicle.json"
SAMPLE_TRACK = REPO_ROOT / "database" / "data" / "sample_track.json"


def lumped(car, drag_area_m2=1.10, downforce_area_m2=2.9, aero_balance_front=0.42):
    """The car with constant aero coefficients (no wings, ground effect or stall).

    For tests of the other modules, whose closed-form checks need a fixed
    C_D A, C_L A and front share.
    """
    package = aero.lumped_package(
        car.aero.name, car.aero.mass_kg, drag_area_m2, downforce_area_m2, aero_balance_front
    )
    return replace(car, aero=package)


@pytest.fixture(scope="session")
def data():
    return load_physics_data()


@pytest.fixture(scope="session")
def car(data):
    return load_car(SAMPLE_CAR, data)


@pytest.fixture(scope="session")
def env(data):
    return default_environment(data)


@pytest.fixture(scope="session")
def cal(data):
    return data.calibration
