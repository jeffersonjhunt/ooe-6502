#pragma once

/**
 * @file fault_devices.h
 * @brief Test-only faults for the diagnostics' suites (hw/diag.md, answer 8 and plan 2): moved into the test API.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The overlays moved to the test API (components/test_api/include/ooe/fault_devices.h, test API 0.8.0: oo-2's
 * hw/design.md, "Fault injection for the diagnostics"), as they were, in the same namespace (ooe::test); this
 * header forwards, so test_bios_diag includes it as before.
 */

#include "ooe/fault_devices.h"
