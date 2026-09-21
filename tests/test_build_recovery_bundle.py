#!/usr/bin/env python3
"""Check that the factory bundle enters Recovery on its first boot."""

from __future__ import annotations

import importlib.util
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "build_recovery_bundle", ROOT / "tools" / "build_recovery_bundle.py"
)
assert SPEC and SPEC.loader
BUNDLE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = BUNDLE
SPEC.loader.exec_module(BUNDLE)


class FirstBootBundleTest(unittest.TestCase):
    def test_application_is_empty_and_recovery_is_present(self) -> None:
        source_partitions = [
            BUNDLE.Partition(1, 2, 0x9000, 0x6000, "nvs"),
            BUNDLE.Partition(1, 1, 0xF000, 0x1000, "phy_init"),
            BUNDLE.Partition(0, 0, 0x10000, 0x650000, "factory"),
            BUNDLE.Partition(1, 2, 0x660000, 0x4000, "store"),
            BUNDLE.Partition(1, 2, 0x6BC000, 0x4000, "netcfg"),
            BUNDLE.Partition(0, 0x20, 0x6C0000, 0x140000, "recovery"),
        ]
        merged = bytearray(b"\xff" * (BUNDLE.PARTITION_TABLE_OFFSET + 0x1000))
        merged[BUNDLE.PARTITION_TABLE_OFFSET:BUNDLE.PARTITION_TABLE_OFFSET + BUNDLE.PARTITION_TABLE_SIZE] = \
            BUNDLE.encode_partition_table(source_partitions)
        merged.extend(b"\xff" * (0x10000 - len(merged)))
        merged.extend(b"\xe9demo app")

        image, partitions = BUNDLE.build_factory_image(
            bytes(merged), b"\xe9bootloader", b"\xe9recovery"
        )

        self.assertEqual(image[0x10000:BUNDLE.NETCFG_OFFSET],
                         b"\xff" * (BUNDLE.NETCFG_OFFSET - 0x10000))
        self.assertEqual(image[BUNDLE.RECOVERY_OFFSET:BUNDLE.RECOVERY_OFFSET + 9],
                         b"\xe9recovery")
        self.assertEqual(partitions[-1].label, "recovery")


if __name__ == "__main__":
    unittest.main()
