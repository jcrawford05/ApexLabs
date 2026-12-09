from dataclasses import replace
from pathlib import Path

import pytest

from apexphys import aero
from apexphys.params import default_environment, load_car, load_physics_data
from apexphys.types import ConditionsCalibration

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


def flat_grip(car):
    """The car on tires with a constant friction coefficient ``peak_grip_coeff``.

    Load sensitivity and the pressure factor are switched off, so closed-form
    checks can use ``mu * load``.
    """
    return replace(
        car, tire=replace(car.tire, load_sensitivity=0.0, pressure_loss_per_pa2=0.0)
    )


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
    """The calibration with the track-condition effects switched off.

    The Core tests check closed forms (mu g, sqrt(mu g r), ...), which the
    placeholder conditions model of conditions.py would scale. Tests of that
    model use ``full_cal``.
    """
    return replace(data.calibration, conditions=ConditionsCalibration())


@pytest.fixture(scope="session")
def full_cal(data):
    """The calibration as loaded, track-condition effects included."""
    return data.calibration
