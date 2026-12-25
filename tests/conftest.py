# SPDX-License-Identifier: Apache-2.0
"""Make the pure protocol module importable without Home Assistant."""

import importlib.util
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
PROTOCOL_PATH = ROOT / "custom_components" / "thread_sensortag" / "protocol.py"


def load_protocol():
    if "sensortag_protocol" in sys.modules:
        return sys.modules["sensortag_protocol"]
    spec = importlib.util.spec_from_file_location("sensortag_protocol", PROTOCOL_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules["sensortag_protocol"] = module
    spec.loader.exec_module(module)
    return module


try:
    import pytest_homeassistant_custom_component  # noqa: F401
except ImportError:
    # Home Assistant test harness not installed: run the protocol tests only.
    collect_ignore = ["ha"]
