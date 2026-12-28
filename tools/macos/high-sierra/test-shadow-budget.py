"""Static resource regression: legacy sun depth and RGBA16F cascade atlas, not measured VRAM."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
def source(rel):
    return (ROOT / rel).read_text()

class ShadowBudget(unittest.TestCase):
    def test_legacy_allocation(self):
        render = source("crates/rustudio-render/src/render.rs")
        sun = source("crates/rustudio-render/src/sun_shadow.rs")
        mech = source("crates/rustudio-core/src/mech.rs")
        # Confirm both budgeted resources are the ones actually allocated.
        self.assertIn("SunShadows::new(device, &shadow_view, shadow_side)", render)
        self.assertIn("wgpu::TextureFormat::Depth32Float", render)
        self.assertIn("const ATLAS_FORMAT: wgpu::TextureFormat = wgpu::TextureFormat::Rgba16Float", sun)
        self.assertIn("(max_tile / scale).max(1) > depth_side.max(1)", sun)
        self.assertIn("(mech::SUN_SHADOW_ATLAS[0] / scale).max(1)", sun)
        self.assertIn("(mech::SUN_SHADOW_ATLAS[1] / scale).max(1)", sun)
        cap = int(re.search(r"if rustudio_core::rustudio_settings::LEGACY_MAC_GL \{\s*shadow_side = shadow_side\.min\((\d+)\);", render)[1])
        depth = min(cap, int(re.search(r"SHADOW_MAP_TEXELS: u32 = (\d+);", mech)[1]))
        def dims(name):
            return list(map(int, re.search(name + r": \[u32; \d+\] = \[([\d ,]+)\]", mech)[1].split(",")))
        scale = 1
        while max(dims("SUN_CASCADE_TILES")) // scale > depth:
            scale *= 2
        w, h = dims("SUN_SHADOW_ATLAS")
        self.assertEqual((depth, w // scale, h // scale), (512, 800, 512))
        self.assertEqual(depth**2 * 4 + (w // scale) * (h // scale) * 8, 4325376)

if __name__ == "__main__":
    unittest.main()
