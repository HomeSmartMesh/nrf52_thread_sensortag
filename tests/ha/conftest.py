# SPDX-License-Identifier: Apache-2.0
"""Fixtures for the Home Assistant integration tests."""

from unittest.mock import AsyncMock, MagicMock, patch

import pytest


@pytest.fixture(autouse=True)
def auto_enable_custom_integrations(enable_custom_integrations):
    """Load custom_components/ from the repository root."""
    yield


@pytest.fixture
def mock_network():
    """No real UDP socket and no mDNS registration in tests."""
    transport = MagicMock()
    with (
        patch(
            "custom_components.thread_sensortag._start_listener",
            AsyncMock(return_value=transport),
        ) as listener,
        patch(
            "custom_components.thread_sensortag._register_service",
            AsyncMock(return_value=None),
        ) as register,
    ):
        yield listener, register
