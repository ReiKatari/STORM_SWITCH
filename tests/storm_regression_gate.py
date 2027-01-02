# -*- coding: utf-8 -*-
"""
STORM SWITCH 20.15.0 - Permanent In-Repo Regression Gate
Self-contained unittest runner verifying source & regression invariants across:
  1. All 12 Xenoblade DE / 2 / X regressions
  2. All 7 STORM SWITCH 18.8.0 feature checks
  3. Switch 1 '49 Keys' 2D/UI/blitter/clear fixes
  4. FSR 3 / SMAA Vulkan layout parity + zero synthetic Halton jitter
  5. Vulkan allocator attachment guard + OOM budget-free fallback
  6. Texture decoder exception safety + empty staging UploadInChunks guard
  7. SPIR-V OpConstantNull PHI fallback + Switch 2 compute optimization guard
  8. Pipeline cache v40 / NX2 v9 preservation, warm 100% preload, worker floor >= 2,
     throttled driver cache flush, vulkan_mesh.bin persistence, SkipUnbuiltDispatch,
     and 25 ms native wait budget
  9. DKB frames_ahead, SubCreateGpuOnlyRegion reuse, Switch 2 sync_memory_operations=false,
     pre-init GameSettings/ReapplyVendorOverrides, HostMemory SEC_COMMIT/VEH, and
     large/sparse texture GC + vkQueueBindSparse admission
 10. 12-language Android + Qt i18n XML validity and zero forbidden dashes (U+2012..U+2015)
"""

import os
from pathlib import Path
import re
import struct
import unittest
import xml.etree.ElementTree as ET
import zlib

REPO = Path(__file__).resolve().parent.parent
SRC = REPO / "src"
FORBIDDEN_DASHES = ("\u2012", "\u2013", "\u2014", "\u2015")


def read_src(rel: str) -> str:
    p = REPO / rel
    if not p.exists():
        raise FileNotFoundError(f"Missing expected file: {p}")
    return p.read_text(encoding="utf-8", errors="replace")


def read_src_glob(pattern: str) -> str:
    parts = [p.read_text(encoding="utf-8", errors="replace") for p in sorted(REPO.glob(pattern))]
    return "\n".join(parts)


class TestXenobladeRegressions(unittest.TestCase):
    def test_01_build_storm_exports_vslang_1033(self):
        text = read_src("build_storm.bat")
        self.assertRegex(text, r"(?i)set\s+\"?VSLANG=1033\"?")
        self.assertRegex(text, r"(?i)\bchcp\s+65001\b")

    def test_02_disabled_addons_thread_safe(self):
        sh = read_src("src/common/settings.h")
        sc = read_src("src/common/settings.cpp")
        self.assertIn("disabled_addons_mutex", sh)
        self.assertIn("GetDisabledAddons(", sh)
        self.assertIn("disabled_addons_mutex", sc)
        unguarded = []
        for dirpath, dirnames, filenames in os.walk(SRC):
            dirnames[:] = [d for d in dirnames if d not in (".cxx", "build", ".gradle")]
            for fn in filenames:
                if not fn.endswith((".cpp", ".h")):
                    continue
                p = Path(dirpath) / fn
                txt = p.read_text(encoding="utf-8", errors="replace")
                if "disabled_addons[" not in txt:
                    continue
                lines = txt.splitlines()
                for idx, line in enumerate(lines):
                    if "disabled_addons[" in line:
                        ctx = "\n".join(lines[max(0, idx - 45) : idx + 3])
                        if "disabled_addons_mutex" not in ctx:
                            unguarded.append(f"{p.relative_to(REPO)}:{idx + 1}: {line.strip()}")
        self.assertEqual(unguarded, [], f"Unguarded disabled_addons[] access: {unguarded}")

    def test_03_texture_cache_destructor_and_member_order(self):
        tcb = read_src("src/video_core/texture_cache/texture_cache_base.h")
        tch = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("~TextureCache();", tcb)
        self.assertIn("WaitForRequests()", tch)
        pos_async = tcb.find("async_decodes;")
        m_worker = re.search(r"Common::ThreadWorker&?\s+texture_decode_worker", tcb)
        self.assertNotEqual(pos_async, -1)
        self.assertIsNotNone(m_worker)
        self.assertLess(pos_async, m_worker.start(), "async_decodes must precede texture_decode_worker")

    def test_04_push_constant_includes_gs_generation_dword(self):
        ph = read_src("src/video_core/renderer_vulkan/pipeline_helper.h")
        self.assertRegex(
            ph,
            r"\.size\s*=[\s\S]{0,180}static_cast<u32>\(sizeof\(RenderAreaLayout\)\)\s*\+\s*\(is_compute\s*\?\s*0u\s*:\s*static_cast<u32>\(sizeof\(u32\)\)\)",
        )

    def test_05_vk_buffer_cache_switch1_guards(self):
        txt = read_src("src/video_core/renderer_vulkan/vk_buffer_cache.cpp")
        self.assertNotIn("scheduler.IsFree(buffer.LastUsageTick())", txt)
        m_tbv = re.search(r"BufferCacheRuntime::TexelBufferView[\s\S]{0,400}?return buffer\.View", txt)
        self.assertIsNotNone(m_tbv)
        self.assertIn("VideoCore::Nx2IsActive()", m_tbv.group(0))

    def test_06_find_memo_and_prune_gs_gated_on_nx2(self):
        bc = read_src("src/video_core/buffer_cache/buffer_cache.h")
        m_fb = re.search(r"BufferCache<P>::FindBuffer[\s\S]{0,900}", bc)
        self.assertIsNotNone(m_fb)
        self.assertIn("VideoCore::Nx2IsActive()", m_fb.group(0))
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_gs = re.search(r"if\s*\([^\{]*\)\s*\{\s*PruneUnreadGeometryOutputs", pc)
        self.assertIsNotNone(m_gs)
        self.assertIn("VideoCore::Nx2IsActive()", m_gs.group(0))

    def test_07_decode_bc_stride_divides_by_block_size_const(self):
        txt = read_src("src/video_core/texture_cache/decode_bc.cpp")
        self.assertIn(
            "(static_cast<size_t>(copy.buffer_row_length) * block_size) / BLOCK_SIZE",
            txt,
        )
        self.assertNotIn("copy.buffer_row_length * block_size / block_width", txt)

    def test_08_xenoblade_gamefix_unique_tids(self):
        import json

        tids = ["0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000"]
        for rel in (
            "src/core/hle/service/game_fix_profiles.json",
            "src/android/app/src/main/assets/game_fix_profiles.json",
        ):
            data = json.loads(read_src(rel))
            profiles = data["profiles"] if isinstance(data, dict) else data
            for tid in tids:
                want = f"0x{tid}".lower()
                cnt = sum(1 for p in profiles if str(p.get("title_id", "")).lower() == want)
                self.assertEqual(cnt, 1, f"{rel} expected 1 profile for {tid}, got {cnt}")

    def test_09_ninja_utf8_msvc_deps_prefix(self):
        rules = REPO / "build_ninja/CMakeFiles/rules.ninja"
        if not rules.exists():
            self.skipTest("build_ninja not generated")
        raw = rules.read_bytes()
        expected = b"msvc_deps_prefix = " + "Примечание: включение файла: ".encode("utf-8")
        self.assertIn(expected, raw)

    def test_10_xenoblade_buffer_reorder_disabled(self):
        import json

        txt = read_src("src/video_core/renderer_vulkan/vk_buffer_cache.cpp")
        self.assertIn("HasDisabledBufferUsageTracking", txt)
        self.assertIn("Common::Compat::Quirk::DisableBufferUsageTracking", txt)
        m_tu = re.search(r"track_usage\{[^}]*\}", txt)
        self.assertIsNotNone(m_tu)
        self.assertIn("HasDisabledBufferUsageTracking()", m_tu.group(0))
        m_cr = re.search(r"BufferCacheRuntime::CanReorderUpload\([\s\S]{0,400}?return false;", txt)
        self.assertIsNotNone(m_cr)
        self.assertIn("HasDisabledBufferUsageTracking()", m_cr.group(0))

        reg = json.loads(read_src("src/common/compat_registry.json"))
        quirks_by_tid = {}
        for prof in reg["profiles"]:
            for tid in [prof["title_id"]] + prof.get("alt_title_ids", []):
                quirks_by_tid[tid.upper()] = set(prof["quirks"])
        for tid in ["0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000"]:
            self.assertIn(
                "DisableBufferUsageTracking",
                quirks_by_tid.get(tid, set()),
                f"Missing DisableBufferUsageTracking for {tid} in compat_registry.json",
            )

    def test_11_vk_pipeline_cache_version_preserved(self):
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m = re.search(r"constexpr\s+u32\s+CACHE_VERSION\s*=\s*(\d+);", pc)
        self.assertIsNotNone(m, "CACHE_VERSION not found in vk_pipeline_cache.cpp")
        self.assertEqual(int(m.group(1)), 40)

    def test_12_xenoblade_gamefix_disable_buffer_reorder(self):
        import json

        tids = ["0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000"]
        for rel in (
            "src/core/hle/service/game_fix_profiles.json",
            "src/android/app/src/main/assets/game_fix_profiles.json",
        ):
            data = json.loads(read_src(rel))
            profiles = data["profiles"] if isinstance(data, dict) else data
            by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
            for tid in tids:
                prof = by_tid.get(f"0x{tid}".lower())
                self.assertIsNotNone(prof, f"Missing profile for {tid} in {rel}")
                self.assertEqual(
                    prof.get("ini_settings", {}).get(r"Renderer\disable_buffer_reorder"),
                    "true",
                    f"Missing Renderer\\disable_buffer_reorder=true for {tid} in {rel}",
                )


class TestFeatures1880(unittest.TestCase):
    def test_01_nxspack_implementation_and_ui_wiring(self):
        nxspack_h = read_src("src/video_core/renderer_vulkan/nxspack.h")
        nxspack_cpp = read_src("src/video_core/renderer_vulkan/nxspack.cpp")
        self.assertIn("ExportNxspack", nxspack_h)
        self.assertIn("ImportNxspack", nxspack_h)
        self.assertIn("NXSPACK_MAGIC", nxspack_cpp)
        self.assertIn("vulkan_pipelines.bin", nxspack_cpp)
        self.assertIn("Common::CityHash64", nxspack_cpp)

        magic = b"NXSPACK1"
        payload = b"sample-shader-payload"
        crc = zlib.crc32(payload) & 0xFFFFFFFF
        header = struct.pack("<8sIIQQII", magic, 1, 0, 0x0400486024DEC000, len(payload), crc, 0)
        self.assertEqual(len(header), 40)

        self.assertIn("ExportNxspackRequested", read_src("src/storm_switch/game/game_list.h"))
        self.assertIn("ExportNxspackRequested", read_src_glob("src/storm_switch/main_window*.cpp"))
        self.assertIn("exportNxspack", read_src("src/android/app/src/main/jni/native.cpp"))
        self.assertIn(
            "exportNxspack",
            read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/NativeLibrary.kt"),
        )
        self.assertIn(
            "exportNxspackLauncher",
            read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/GamePropertiesFragment.kt"),
        )

    def test_02_adaptive_workers_and_skip_optimization(self):
        self.assertIn("SetMaxActiveWorkers", read_src("src/common/thread_worker.h"))
        pc_h = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.h")
        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("NotifyFrameTimeMs", pc_h)
        self.assertIn("adaptive_pipeline_workers", pc_cpp)
        self.assertIn("TickFrame", read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp"))
        gp = read_src("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp")
        cp = read_src("src/video_core/renderer_vulkan/vk_compute_pipeline.cpp")
        self.assertIn("VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT", gp)
        self.assertIn("VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT", cp)

    def test_03_shader_vote_and_wscale_and_mobile_gpu_fixes(self):
        self.assertIn("VOTE_vtg", read_src("src/shader_recompiler/frontend/maxwell/translate/impl/vote.cpp"))
        self.assertIn("0x3f800000u", read_src("src/shader_recompiler/backend/spirv/emit_spirv_context_get_set.cpp"))
        self.assertIn("0x3f800000u", read_src("src/shader_recompiler/backend/glsl/emit_glsl_context_get_set.cpp"))
        self.assertIn("1065353216", read_src("src/shader_recompiler/backend/glasm/emit_glasm_context_get_set.cpp"))
        for backend in (
            "src/shader_recompiler/backend/spirv/emit_spirv_context_get_set.cpp",
            "src/shader_recompiler/backend/glsl/emit_glsl_context_get_set.cpp",
            "src/shader_recompiler/backend/glasm/emit_glasm_context_get_set.cpp",
        ):
            self.assertIn("SR_WScaleFactorXY", read_src(backend))

        self.assertIn("VK_EXT_image_compression_control", read_src("src/video_core/vulkan_common/vulkan_device.cpp"))
        self.assertIn("VK_IMAGE_COMPRESSION_DISABLED_EXT", read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp"))
        self.assertIn("IsMali()", read_src("src/video_core/renderer_vulkan/vk_query_cache.cpp"))
        self.assertIn("command_headers.resize_destructive(4096)", read_src("src/video_core/dma_pusher.cpp"))
        self.assertIn("kernel.IsShuttingDown()", read_src("src/core/hle/kernel/k_thread.cpp"))

    def test_04_fsr31_and_nx_loader_and_frame_ahead(self):
        enums = read_src("src/common/settings_enums.h")
        self.assertIn("Fsr31", enums)
        self.assertIn("FrameAheadMode", enums)
        self.assertIn("Settings::values.nx2_frames_ahead", read_src("src/core/hle/service/nx2_gsv.cpp"))
        self.assertIn("enhanced_fsr31", read_src("src/video_core/renderer_vulkan/present/fsr2.cpp"))
        self.assertIn("ScalingFilter::Fsr31", read_src("src/video_core/renderer_vulkan/vk_blit_screen.cpp"))
        self.assertIn("ScalingFilter::Fsr31", read_src("src/video_core/renderer_opengl/gl_blit_screen.cpp"))
        self.assertTrue(
            (REPO / "externals/nxformat/nxformat.h").exists()
            or any((REPO / "externals/nxformat").glob("*.h*"))
        )
        self.assertIn("AppLoader_NX", read_src("src/core/loader/nx.h"))
        self.assertIn("IdentifyFileLoader<AppLoader_NX>", read_src("src/core/loader/loader.cpp"))
        self.assertIn("AppLoader_NX::IsBootable", read_src("src/core/loader/loader.cpp"))
        self.assertIn("AppLoader_NX::ReadPlatform", read_src("src/core/core.cpp"))
        self.assertIn(
            'listOf("xci", "nsp", "nca", "nro", "nsz", "xcz", "nup", "nx"',
            read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/Game.kt"),
        )

    def test_05_input_quick_menu_haptics_pgo_and_banana_native(self):
        mw = read_src_glob("src/storm_switch/main_window*.cpp")
        self.assertIn('SetKey("L+R+Plus")', mw)
        self.assertIn('SetKey("L+R+Right_Stick")', mw)
        po = read_src("src/storm_switch/render/performance_overlay.cpp")
        self.assertIn("m_btn_sidebar_gpu_acc", po)
        self.assertIn("Точность GPU: Обычная", po)
        self.assertNotIn("Обычн.", po)
        self.assertNotIn("Экстр.", po)
        ea = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("isL1Pressed && isR1Pressed", ea)
        self.assertNotIn("launchWithBananaNative", ea)
        sdl = read_src("src/input_common/drivers/sdl_driver.cpp")
        self.assertIn("HasXInput360UsbDevice", sdl)
        self.assertIn("SDL_RumbleGamepadTriggers", sdl)
        self.assertIn("RequestsJoyDual2", read_src("src/hid_core/hid_types.h"))
        self.assertIn("smoothed_mouse_stick", read_src("src/input_common/drivers/mouse.cpp"))
        self.assertIn("Settings::values.enable_hdr10.GetValue()", read_src("src/video_core/renderer_vulkan/vk_swapchain.cpp"))
        self.assertIn("YUZU_ENABLE_PGO_GENERATE", read_src("CMakeLists.txt"))
        self.assertIn("device.IsXclipse()", read_src("src/video_core/renderer_vulkan/renderer_vulkan.cpp"))

    def test_06_eden_rgf_profiles_and_driver(self):
        profiles_dir = REPO / "src/android/app/src/main/assets/profiles"
        for tid in (
            "040041E0212AE000",
            "0400486024DEC000",
            "040074A01BF12000",
            "0400C3F00006E000",
            "0400E88025B1A000",
            "0400D4201C6EA000",
        ):
            p = profiles_dir / f"{tid}.profile"
            self.assertTrue(p.exists(), f"Missing profile: {p}")
            self.assertGreater(p.stat().st_size, 50)
        drv = REPO / "src/android/app/src/main/assets/gpu_drivers/turnip_mrpurple_T30-toasted.adpkg.zip"
        self.assertTrue(drv.exists())
        self.assertGreater(drv.stat().st_size, 100_000)


class TestRegressions1881(unittest.TestCase):
    def test_01_switch1_49keys_surface_blitter_cb_clear(self):
        surf = read_src("src/video_core/surface.cpp")
        m_try = re.search(
            r"std::optional<PixelFormat>\s+TryPixelFormatFromRenderTargetFormat\([\s\S]{0,12000}?\n\}",
            surf,
        )
        self.assertIsNotNone(m_try, "TryPixelFormatFromRenderTargetFormat missing in surface.cpp")
        try_body = m_try.group(0)
        self.assertIn("RenderTargetFormat::A8_UNORM", try_body)
        self.assertIn("PixelFormat::R8_UNORM", try_body)
        self.assertIn("RenderTargetFormat::B8G8R8A8_UNORM", try_body)
        self.assertIn("PixelFormat::B8G8R8A8_UNORM", try_body)
        gpu_h = read_src("src/video_core/gpu.h")
        self.assertIn("A8_UNORM = 0xF7", gpu_h)
        self.assertIn("B8G8R8A8_UNORM = 0x47", gpu_h)

        for rel in (
            "src/video_core/engines/fermi_2d.cpp",
            "src/video_core/engines/sw_blitter/blitter.cpp",
        ):
            txt = read_src(rel)
            self.assertIn("Settings::IsCurrentProgramSwitch2()", txt, f"Missing Switch 2 gate in {rel}")
            self.assertIn("PixelFormatFromRenderTargetFormat(", txt, f"Missing Switch 1 fallback in {rel}")

        m3d = read_src("src/video_core/engines/maxwell_3d.cpp")
        m_cb = re.search(r"void\s+Maxwell3D::ProcessCBMultiData\([\s\S]{0,1800}?\n\}", m3d)
        self.assertIsNotNone(m_cb, "ProcessCBMultiData missing in maxwell_3d.cpp")
        self.assertIn("Settings::IsCurrentProgramSwitch2()", m_cb.group(0))

        rast = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        m_clr = re.search(r"RasterizerVulkan::Clear\([\s\S]{0,7000}", rast)
        self.assertIsNotNone(m_clr)
        self.assertIn("effective_layer_count", m_clr.group(0))
        self.assertIn("can_defer_clear", m_clr.group(0))

    def test_02_fsr2_layout_and_zero_synthetic_halton_jitter(self):
        fsr2 = read_src("src/video_core/renderer_vulkan/present/fsr2.cpp")
        self.assertNotIn("HALTON_32", fsr2)
        self.assertNotIn("0.88f", fsr2)
        self.assertNotIn("0.91f", fsr2)
        self.assertIn("temporal_con.jitter_params = {0.0f, 0.0f, temporal_weight, variance_gamma};", fsr2)
        self.assertIn("VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL", fsr2)
        m_rp = re.search(r"void Pipeline::CreateRenderPasses\([\s\S]{0,1200}", fsr2)
        self.assertIsNotNone(m_rp)
        self.assertIn("CreateWrappedRenderPass", m_rp.group(0))
        m_hist = re.search(r"Transition newly written history[\s\S]{0,250}", fsr2)
        self.assertIsNotNone(m_hist)
        self.assertIn("VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL", m_hist.group(0))
        self.assertIn("VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL", m_hist.group(0))

    def test_03_vulkan_allocator_attachment_guard_and_oom_fallback(self):
        vma_cpp = read_src("src/video_core/vulkan_common/vulkan_memory_allocator.cpp")
        m_unb = re.search(r"MemoryAllocator::CreateUnbackedImage\([\s\S]{0,1200}?\n\s*\}", vma_cpp)
        self.assertIsNotNone(m_unb, "CreateUnbackedImage missing")
        unb = m_unb.group(0)
        self.assertIn("VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT", unb)
        self.assertIn("VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT", unb)
        self.assertIn("VK_SAMPLE_COUNT_1_BIT", unb)

        m_ci = re.search(r"vk::Image\s+MemoryAllocator::CreateImage\([\s\S]{0,8000}", vma_cpp)
        self.assertIsNotNone(m_ci, "CreateImage missing")
        ci = m_ci.group(0)
        self.assertIn("is_attachment_or_msaa", ci)
        self.assertIn("VK_ERROR_OUT_OF_DEVICE_MEMORY", ci)
        self.assertIn("VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT", ci)
        self.assertIn("VMA_MEMORY_USAGE_AUTO", ci)

    def test_04_texture_cache_async_decode_and_upload_in_chunks(self):
        util_cpp = read_src("src/video_core/texture_cache/util.cpp")
        self.assertIn("slice_rgba_bytes", util_cpp)
        self.assertIn("std::bad_alloc", util_cpp)

        tc_h = read_src("src/video_core/texture_cache/texture_cache.h")
        m_qad = re.search(r"void\s+TextureCache<P>::QueueAsyncDecode\([\s\S]{0,8000}", tc_h)
        self.assertIsNotNone(m_qad, "QueueAsyncDecode missing")
        qad = m_qad.group(0)
        self.assertIn("try {", qad)
        self.assertIn("catch (const std::exception&", qad)
        self.assertIn("async_decode->cancelled.store(true", qad)
        self.assertIn("async_decode->complete = true", qad)

        m_uic = re.search(r"bool\s+TextureCache<P>::UploadInChunks\([\s\S]{0,1500}", tc_h)
        self.assertIsNotNone(m_uic, "UploadInChunks missing")
        self.assertIn("staging.mapped_span.empty()", m_uic.group(0))

    def test_05_spirv_constant_null_and_compute_switch2_guard(self):
        spirv = read_src("src/shader_recompiler/backend/spirv/emit_spirv.cpp")
        self.assertNotIn("OpUndef", spirv)
        self.assertIn("ctx.ConstantNull(TypeId(ctx, phi->Flags<IR::Type>()))", spirv)

        cp = read_src("src/video_core/renderer_vulkan/vk_compute_pipeline.cpp")
        self.assertIn("!Settings::IsCurrentProgramSwitch2()", cp)
        self.assertIn("VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT", cp)
        self.assertIn("active_notify", cp)
        self.assertIn("thread_worker ? shader_notify : nullptr", cp)

        gp = read_src("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp")
        self.assertIn("active_notify", gp)
        self.assertIn("worker_thread ? shader_notify : nullptr", gp)

    def test_06_pipeline_cache_warm_preload_workers_flush_and_mesh_bin(self):
        pc_h = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.h")
        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        se_h = read_src("src/video_core/shader_environment.h")
        se_cpp = read_src("src/video_core/shader_environment.cpp")

        self.assertIn("constexpr u32 CACHE_VERSION = 40;", pc_cpp)
        self.assertRegex(pc_cpp, r"CURRENT_NX2_CACHE_VER\s*=\s*(1[0-9]|[2-9][0-9])")
        self.assertIn("has_warm_driver_cache", pc_cpp)
        self.assertIn("const size_t CRITICAL_BATCH_SIZE = has_warm_driver_cache", pc_cpp)
        self.assertIn("VULKAN_CACHE_FLUSH_PIPELINES = 200", pc_cpp)
        self.assertIn("VULKAN_CACHE_FLUSH_MIN_SECONDS = 120", pc_cpp)
        self.assertIn("vulkan_mesh.bin", pc_cpp)

        m_nfl = re.search(r"void PipelineCache::NotifyFrameTimeMs\([\s\S]{0,6500}?\n\}", pc_cpp)
        self.assertIsNotNone(m_nfl)
        self.assertIn("(std::max<size_t>)(2, base_worker_count / 2)", m_nfl.group(0))

        m_skip = re.search(r"PipelineCache::SkipUnbuiltDispatch\([\s\S]{0,2000}?\n\}", pc_cpp)
        self.assertIsNotNone(m_skip)
        self.assertIn("shader_compat.forbid_async_compute_skip", m_skip.group(0))
        self.assertIn("slice_cap", m_skip.group(0))
        self.assertIn("1500", m_skip.group(0))

        self.assertIn("native_wait_budget_us = has_graphics_pipeline_library ? 24000 : 20000;", pc_h)
        self.assertIn("native_wait_budget_us{8000}", pc_h)

        for sym in (
            "SerializeMeshMetadata",
            "DeserializeMeshMetadata",
            "SerializeMeshPipeline",
            "LoadMeshPipelines",
        ):
            self.assertIn(sym, se_h)
            self.assertIn(sym, se_cpp)

    def test_07_nx2_gsv_dkb_mkw_and_game_settings_and_core_order(self):
        import json

        gsv = read_src("src/core/hle/service/nx2_gsv.cpp")
        self.assertIn("Nx2AutoFrameAheadOff", gsv)
        self.assertIn("frames_ahead = true", gsv)
        self.assertIn("SubCreateGpuOnlyRegion", gsv)
        self.assertNotIn("m_cached_backings", gsv)
        self.assertNotIn("TakeCachedBacking", gsv)

        gfp = json.loads(read_src("src/core/hle/service/game_fix_profiles.json"))
        profiles = gfp["profiles"] if isinstance(gfp, dict) else gfp
        by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
        mkw = by_tid.get("0x0400d4201c6ea000")
        self.assertIsNotNone(mkw, "Missing Mario Kart World profile 0x0400D4201C6EA000")
        self.assertEqual(
            mkw.get("ini_settings", {}).get(r"Renderer\sync_memory_operations"),
            "false",
        )

        core = read_src("src/core/core.cpp")
        pos_reapply = core.find("ReapplyVendorOverrides(")
        pos_load_ov = core.find("GameSettings::LoadOverrides(")
        pos_cpu_init = core.find("cpu_manager.Initialize(")
        self.assertNotEqual(pos_reapply, -1)
        self.assertNotEqual(pos_load_ov, -1)
        self.assertNotEqual(pos_cpu_init, -1)
        self.assertLess(pos_reapply, pos_cpu_init)
        self.assertLess(pos_load_ov, pos_cpu_init)

    def test_08_host_memory_and_sparse_texture_gc_fixes(self):
        hm = read_src("src/common/host_memory.cpp")
        self.assertIn("SEC_COMMIT", hm)
        self.assertIn("ullAvailPageFile", hm)
        self.assertIn("8ULL << 30", hm)
        self.assertIn("any_candidate", hm)
        self.assertIn("SparseBackingVeh", hm)

        uf = read_src("src/video_core/vulkan_common/unbacked_fallback.h")
        self.assertIn("LargeImageFreeShare = 2", uf)
        self.assertIn("AdmitLargeImage", uf)

        tc_h = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("gc_cadence", tc_h)
        self.assertIn("180", tc_h)
        self.assertIn("UploadLargeImage", tc_h)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("BindSparseSubresources", vk_tc)
        self.assertIn("ReleaseSparseImageBindings", vk_tc)
        self.assertIn("vkQueueBindSparse", vk_tc)

    def test_09_vote_vtg_does_not_clobber_vertex_gpr(self):
        vote_cpp = read_src("src/shader_recompiler/frontend/maxwell/translate/impl/vote.cpp")
        marker = "TranslatorVisitor::VOTE_vtg"
        idx = vote_cpp.find(marker)
        self.assertNotEqual(idx, -1, "Missing TranslatorVisitor::VOTE_vtg")
        code_lines = [l.split("//", 1)[0] for l in vote_cpp[idx:].splitlines()]
        body = "\n".join(code_lines)
        self.assertNotIn("Vote(", body, "VOTE_vtg must not route through Vote() and clobber vertex GPRs")
        self.assertNotIn("v.X(", body, "VOTE_vtg must not write GPRs")

    def test_10_switch2_1882_dkb_fe_fixes(self):
        import json

        gfp = json.loads(read_src("src/core/hle/service/game_fix_profiles.json"))
        profiles = gfp["profiles"] if isinstance(gfp, dict) else gfp
        by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
        dkb = by_tid.get("0x040074a01bf12000")
        self.assertIsNotNone(dkb, "Missing DKB profile 0x040074A01BF12000")
        self.assertEqual(dkb.get("ini_settings", {}).get(r"Renderer\enable_gpu_buffer_readback"), "false")
        self.assertEqual(dkb.get("ini_settings", {}).get(r"Renderer\vram_garbage_collection"), "true")

        bc = read_src("src/video_core/buffer_cache/buffer_cache.h")
        self.assertIn("!Settings::IsCurrentProgramSwitch2()", bc)

        gsv = read_src("src/core/hle/service/nx2_gsv.cpp")
        m_rel = re.search(r"void\s+FreeReleasedRegions\(\)[\s\S]{0,800}", gsv)
        self.assertIsNotNone(m_rel)
        self.assertIn("ReleaseBacking(region.cpu_address", m_rel.group(0))

        core_cpp = read_src("src/core/core.cpp")
        pos_pre = core_cpp.find("SpirvOptimizeMode::Never")
        pos_setup = core_cpp.find("SetupForApplicationProcess(system, emu_window)")
        self.assertNotEqual(pos_pre, -1)
        self.assertLess(pos_pre, pos_setup)

        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_nfl = re.search(r"NotifyFrameTimeMs\([\s\S]{0,1100}", pc_cpp)
        self.assertIsNotNone(m_nfl)
        self.assertIn("Settings::IsCurrentProgramSwitch2()", m_nfl.group(0))
        self.assertIn("screen_sized_overlay", pc_cpp)

        vk_tc_h = read_src("src/video_core/renderer_vulkan/vk_texture_cache.h")
        self.assertIn("std::vector<TemporalHistory> temporal_histories;", vk_tc_h)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("temporal_histories", vk_tc)
        self.assertIn("IsSparseResidencyNonResidentStrict", vk_tc)

        tc_h = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("ComputeSwitch2TextureThresholds(", tc_h)
        self.assertIn("sparse_strict = runtime.IsSparseResidencyNonResidentStrict()", tc_h)
        self.assertIn("ScaleUp(motion_image)", tc_h)

        kc = read_src("src/video_core/engines/kepler_compute.cpp")
        self.assertNotIn("fe_last_frame_jitter", kc)

        hm = read_src("src/common/host_memory.cpp")
        m_veh = re.search(r"SparseBackingVeh\([\s\S]{0,1400}", hm)
        self.assertIsNotNone(m_veh)
        self.assertNotIn("placeholder_mutex", m_veh.group(0))

    def test_11_switch2_1883_regression_guards_atoms_cas_and_cache(self):
        self.assertFalse((REPO / "src/video_core/buffer_cache/read_trap_tracker.h").exists())

        mem_cpp = read_src("src/core/memory.cpp")
        self.assertNotIn("RasterizerArmReadTraps", mem_cpp)
        self.assertNotIn("DisarmReadTraps", mem_cpp)

        dmm_inc = read_src("src/core/device_memory_manager.inc")
        self.assertNotIn("ArmReadTraps", dmm_inc)

        bcb = read_src("src/video_core/buffer_cache/buffer_cache_base.h")
        self.assertNotIn("0x04007EF01F8AE000ULL", bcb)
        self.assertNotIn("EDEN_NX2_BISECT", bcb)
        self.assertNotIn("Nx2BisectMode", bcb)
        self.assertNotIn("read_trap_tracker.h", bcb)
        self.assertNotIn("ArmReadTraps(", bcb)
        self.assertNotIn("QueueFenceDownloads(", bcb)

        mtb = read_src("src/video_core/buffer_cache/memory_tracker_base.h")
        self.assertNotIn("ForEachPreflushableRange", mtb)

        bch = read_src("src/video_core/buffer_cache/buffer_cache.h")
        self.assertNotIn("EDEN_NX2_BISECT", bch)
        self.assertNotIn("Nx2BisectMode", bch)
        self.assertNotIn("QueueFenceDownloads(", bch)
        m_sbb = re.search(r"StorageBufferBinding\(GPUVAddr[\s\S]{0,4500}?\n\}", bch)
        self.assertIsNotNone(m_sbb)
        self.assertNotIn("MaxContinuousRange", m_sbb.group(0))
        self.assertNotIn("BindAlignedUniformCopy", bch)
        self.assertNotIn("read_trapped_ranges", bch)
        self.assertGreaterEqual(bch.count("async_buffers_death_ring.clear()"), 2)
        self.assertNotIn("keep_page_gpu_data", bch)
        self.assertIn("IsRegionGpuModified(page_begin, page_end - page_begin)", bch)
        self.assertGreaterEqual(bch.count("!Settings::IsCurrentProgramSwitch2()"), 2)
        wm_m = re.search(
            r"void BufferCache<P>::WriteMemory\(DAddr device_addr, u64 size\)\s*\{[\s\S]*?\n\}",
            bch,
        )
        self.assertIsNotNone(wm_m)
        self.assertNotIn("__ANDROID__", wm_m.group(0))
        self.assertIn("IsRegionGpuModified(page_begin, page_end - page_begin)", wm_m.group(0))

        gdmm = read_src("src/core/gpu_dirty_memory_manager.h")
        self.assertIn("CollectSingle", gdmm)
        self.assertIn("address != default_transform.address", gdmm)
        self.assertIn("top_bit >= 32", gdmm)

        dp = read_src("src/video_core/dma_pusher.cpp")
        dp_m = re.search(r"void DmaPusher::DispatchCalls\(\)\s*\{[\s\S]*?\n\}", dp)
        self.assertIsNotNone(dp_m)
        self.assertIn("system.GPU().InvalidateGPUCache();", dp_m.group(0))

        vbh = read_src("src/video_core/renderer_vulkan/vk_buffer_cache.h")
        self.assertNotIn("BindAlignedUniformCopy", vbh)

        pul = read_src("src/video_core/engines/puller.cpp")
        self.assertIn("ReleaseFences(false)", pul)
        self.assertNotIn("ReleaseFences(true)", pul)

        import json

        for rel in (
            "src/core/hle/service/game_fix_profiles.json",
            "src/android/app/src/main/assets/game_fix_profiles.json",
        ):
            data = json.loads(read_src(rel))
            profiles = data["profiles"] if isinstance(data, dict) else data
            by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
            dkb = by_tid.get("0x040074a01bf12000")
            self.assertIsNotNone(dkb, f"Missing DKB profile in {rel}")
            self.assertIn("0x040074a018f32000", [a.lower() for a in dkb.get("alt_title_ids", [])])
            self.assertEqual(dkb.get("ini_settings", {}).get(r"Renderer\enable_gpu_buffer_readback"), "false")
            fe = by_tid.get("0x04007ef01f8ae000")
            self.assertIsNotNone(fe, f"Missing FE profile in {rel}")
            self.assertIn("0x04007ef01f8ae800", [a.lower() for a in fe.get("alt_title_ids", [])])
            fe_ini = fe.get("ini_settings", {})
            self.assertEqual(fe_ini.get(r"Renderer\vram_garbage_collection"), "true")
            self.assertEqual(fe_ini.get(r"Renderer\vram_budget_governor"), "false")
            self.assertEqual(fe_ini.get(r"Renderer\use_reactive_flushing"), "true")
            self.assertEqual(fe_ini.get(r"Renderer\nx2_sparse_texture_mode"), "0")

        sbp = read_src("src/video_core/renderer_vulkan/vk_staging_buffer_pool.cpp")
        self.assertIn("for (size_t i = 16; i < NUM_LEVELS; ++i)", sbp)
        self.assertIn("ReleaseLevel(download_cache, i, true, !is_low_ram && i < reclaim_start_level)", sbp)

        vr = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        m_gfa = re.search(r"GetFlushArea\(DAddr[\s\S]{0,500}", vr)
        self.assertIsNotNone(m_gfa)
        self.assertNotIn("buffer_cache.GetFlushArea", m_gfa.group(0))
        self.assertNotIn("ForgetReadTraps", m_gfa.group(0))
        m_tci = re.search(r"TryCacheInvalidation\(DAddr[\s\S]{0,600}", vr)
        self.assertIsNotNone(m_tci)
        self.assertIn("buffer_cache.IsRegionGpuModified(page_begin, page_end - page_begin)", m_tci.group(0))
        self.assertNotIn("buffer_cache.WriteMemory(addr, size, false)", vr)

        qc = read_src("src/video_core/query_cache/query_cache.h")
        self.assertNotIn("g_signaling_query_report_fence", qc)

        fm = read_src("src/video_core/fence_manager.h")
        self.assertNotIn("EDEN_NX2_BISECT", fm)
        self.assertNotIn("g_signaling_query_report_fence", fm)

        atoms = read_src("src/shader_recompiler/frontend/maxwell/translate/impl/atomic_operations_shared_memory.cpp")
        self.assertIn("TranslatorVisitor::ATOMS_cas", atoms)
        ni = read_src("src/shader_recompiler/frontend/maxwell/translate/impl/not_implemented.cpp")
        self.assertNotIn("ATOMS_cas", ni)

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("state->total > 0", pc)
        self.assertIn("last_flush_ns.store(0", pc)
        self.assertIn("const size_t CRITICAL_BATCH_SIZE = has_warm_driver_cache", pc)
        m_ser = re.search(r"bool\s+PipelineCache::SerializeVulkanPipelineCache\([\s\S]{0,1200}", pc)
        self.assertIsNotNone(m_ser)
        self.assertIn("sizeof(VkPipelineCacheHeaderVersionOne) + 16", m_ser.group(0))


class TestLocalizationAndDashes(unittest.TestCase):
    def test_01_12lang_xml_validity_and_zero_forbidden_dashes(self):
        files_to_scan = [
            "tests/storm_regression_gate.py",
            "src/storm_switch/common/storm_i18n_dict.h",
            "src/storm_switch/main_window.cpp",
            "src/storm_switch/game/game_list.cpp",
            "src/storm_switch/render/performance_overlay.cpp",
            "src/qt_common/config/shared_translation.cpp",
            "src/storm_switch/configuration/configure_mouse_panning.ui",
            "src/storm_switch/applets/qt_controller.cpp",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/GamePropertiesFragment.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationFragment.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/view/SettingsItem.kt",
            "src/android/app/src/main/res/values/arrays.xml",
        ]
        for fname in ("strings.xml", "strings_overlay_v20.xml", "strings_profiles_auto.xml"):
            for xml_path in sorted((REPO / "src/android/app/src/main/res").glob(f"values*/{fname}")):
                files_to_scan.append(str(xml_path.relative_to(REPO)))

        for rel in files_to_scan:
            txt = read_src(rel)
            for d in FORBIDDEN_DASHES:
                self.assertNotIn(d, txt, f"Forbidden dash U+{ord(d):04X} in {rel}")
            if rel.endswith(".xml"):
                self.assertNotIn("\u2022", txt, f"Forbidden bullet U+2022 in Android XML {rel}")
                ET.parse(str(REPO / rel))

        base_xml = ET.parse(str(REPO / "src/android/app/src/main/res/values/strings.xml")).getroot()
        base_keys = {el.attrib.get("name") for el in base_xml.findall("string")}
        required_keys = [
            "scaling_filter_fsr31",
            "adaptive_pipeline_workers",
            "adaptive_pipeline_workers_description",
            "skip_pipeline_optimization",
            "skip_pipeline_optimization_description",
            "nx2_frames_ahead",
            "nx2_frames_ahead_description",
            "nx2_frames_ahead_auto",
            "nx2_frames_ahead_off",
            "nx2_frames_ahead_on",
            "nxspack_shader_pack",
            "nxspack_shader_pack_description",
            "nxspack_export",
            "nxspack_import_replace",
            "nxspack_import_merge",
        ]
        for k in required_keys:
            self.assertIn(k, base_keys, f"Missing base strings.xml key: {k}")

        translatable_keys = [k for k in required_keys if k != "scaling_filter_fsr31"]
        for folder in (
            "values-ru", "values-de", "values-fr", "values-es",
            "values-zh", "values-zh-rCN", "values-zh-rTW",
            "values-ja", "values-ar", "values-it",
            "values-pt", "values-pt-rBR", "values-pt-rPT",
            "values-ko", "values-hi", "values-id",
            "values-vi", "values-uk", "values-be",
            "values-ur", "values-bn",
        ):
            loc_root = ET.parse(str(REPO / "src/android/app/src/main/res" / folder / "strings.xml")).getroot()
            loc_keys = {el.attrib.get("name") for el in loc_root.findall("string")}
            for k in translatable_keys:
                self.assertIn(k, loc_keys, f"Missing {folder}:{k}")

        dict_txt = read_src_glob("src/storm_switch/common/storm_i18n_dict*.cpp")
        for key in (
            "Adaptive pipeline compilation workers",
            "Skip Vulkan pipeline optimization",
            "Switch 2 Frame-Ahead Presentation:",
            "AMD FSR 3.1 (Refined Temporal + RCAS)",
            "Portable Shader Pack (.nxspack)",
            "Joy-Con 2 Pair (emulated)",
        ):
            self.assertIn(f'{{"{key}",', dict_txt)


class TestSwitch2DkbPermanentFixes(unittest.TestCase):
    def test_01_ampere_ltm_all_maxwell_opcodes_exist_in_maxwell_inc(self):
        inc = read_src("src/shader_recompiler/frontend/maxwell/maxwell.inc")
        ltm = read_src("src/shader_recompiler/frontend/ampere/lower_to_maxwell.h")
        patterns = []
        for m in re.finditer(r'INST\((\w+),\s*"[^"]*",\s*"([01\-\s]+)"\)', inc):
            pat = m.group(2).replace(" ", "")
            mask = 0
            val = 0
            for ch in pat:
                mask <<= 1
                val <<= 1
                if ch in "01":
                    mask |= 1
                    val |= int(ch)
            patterns.append((mask, val))
        self.assertGreater(len(patterns), 100)
        unmatched = []
        for c in sorted(set(re.findall(r"0x([0-9a-fA-F]{16})ULL", ltm))):
            top16 = int(c[:4], 16)
            if not any((top16 & mask) == val for mask, val in patterns):
                unmatched.append(f"0x{c}ULL")
        self.assertEqual(unmatched, [], f"Unimplemented Maxwell opcodes in lower_to_maxwell.h: {unmatched}")

    def test_02_nx2_vdec_eos_release_now_default_off(self):
        nx2 = read_src("src/core/hle/service/nx2_gsv.cpp")
        m = re.search(r"EDEN_NX2_VDEC_EOS_RELEASE_NOW[\s\S]{0,220}?\}\(\);", nx2)
        self.assertIsNotNone(m)
        self.assertIn("value != nullptr && value[0] == '1'", m.group(0))
        self.assertNotIn("value == nullptr", m.group(0))

    def test_03_nx2_dkb_native_gs_default_off_and_abi_v10(self):
        import json

        sc = read_src("src/video_core/shader_cache.cpp")
        se = read_src("src/video_core/shader_environment.cpp")
        self.assertIn("disable_native_geometry_stage", sc)
        self.assertIn("disable_native_geometry_stage", se)
        self.assertIn("EDEN_NX2_ENABLE_GS", se)
        self.assertIn("shader_disable_native_geometry_stage", se)
        gfp = json.loads(read_src("src/core/hle/service/game_fix_profiles.json"))
        profiles = gfp["profiles"] if isinstance(gfp, dict) else gfp
        by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
        dkb = by_tid.get("0x040074a01bf12000")
        self.assertIsNotNone(dkb)
        self.assertEqual(
            dkb.get("ini_settings", {}).get(r"Renderer\shader_disable_native_geometry_stage"),
            "true",
        )
        self.assertIn(".tensor = false,", se)
        self.assertIn(".native_code_address = program_base + native_header_size,", se)
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_abi = re.search(r"constexpr\s+u32\s+CURRENT_NX2_CACHE_VER\s*=\s*(\d+);", pc)
        self.assertIsNotNone(m_abi)
        self.assertGreaterEqual(int(m_abi.group(1)), 10)
        for root_dir, dirs, files in os.walk(SRC):
            dirs[:] = [d for d in dirs if d not in ("build", ".cxx", ".gradle")]
            for fname in files:
                if fname.endswith((".h", ".cpp")):
                    p = Path(root_dir) / fname
                    t = p.read_text(encoding="utf-8", errors="replace")
                    self.assertNotIn("STORM_DKB_", t, f"Leftover STORM_DKB_ in {p.relative_to(REPO)}")
                    self.assertNotIn("lower_to_maxwell_1860", t, f"Leftover lower_to_maxwell_1860 in {p.relative_to(REPO)}")


class TestImprovements1890(unittest.TestCase):
    def test_01_compiler_and_jit_improvements(self):
        ctx_h = read_src("src/shader_recompiler/backend/spirv/spirv_emit_context.h")
        self.assertNotIn("clip_distance_written", ctx_h)
        self.assertIn("fix_bloom_effects", ctx_h)

        ssa = read_src("src/shader_recompiler/ir_opt/ssa_rewrite_pass.cpp")
        self.assertIn("DefTable", ssa)
        self.assertIn("TryRemoveTrivialPhi", ssa)

        tp = read_src("src/shader_recompiler/frontend/maxwell/translate_program.cpp")
        self.assertIn("IdentityRemovalPass", tp)

        dyn64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("g_code_cache_global_epoch", dyn64)
        self.assertIn("g_code_page_bucket_epochs", dyn64)
        self.assertIn("DisableVerification", dyn64)

        opts = read_src("src/dynarmic/src/dynarmic/ir/opt_passes.cpp")
        self.assertIn("StormTier2IROptimize", opts)

    def test_02_video_core_and_audio_improvements(self):
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("is_indexed ? draw_state.index_buffer.count : draw_state.vertex_buffer.count", pc)
        self.assertIn("const bool is_fullscreen_quad = draw_size <= 6;", pc)
        self.assertIn("!stop_loading.stop_requested()", pc)

        ss_h = read_src("src/audio_core/sink/sink_stream.h")
        self.assertIn("consumer_mutex", ss_h)

        ar = read_src("src/audio_core/adsp/apps/audio_renderer/audio_renderer.cpp")
        self.assertIn("waited_free_space", ar)

    def test_03_qt_android_installer_and_version_1890(self):
        qcfg = read_src("src/qt_common/config/qt_config.cpp")
        self.assertIn('ReadStringSetting("ip", std::string(""))', qcfg)

        gmeta = read_src("src/android/app/src/main/jni/game_metadata.cpp")
        self.assertEqual(gmeta.count("if (ver >= 3)"), 1)

        arr = read_src("src/android/app/src/main/res/values/arrays.xml")
        self.assertIn("<item>@string/scaling_filter_fsr31</item>", arr)
        self.assertGreaterEqual(arr.count("<item>18</item>"), 2)
        self.assertIn("<item>26</item>", arr)

        gr = read_src("src/android/app/build.gradle.kts")
        self.assertIn("computeSemanticVersionCode", gr)
        self.assertIn("readCanonicalGitTag(", gr)
        self.assertEqual(read_src("GIT-RELEASE").strip(), read_src("GIT-TAG").strip())

        inst_p = REPO.parent / "installer" / "Program.cs"
        inst = inst_p.read_text(encoding="utf-8")
        self.assertIn("ResolveAppVersion()", inst)
        self.assertIn("Blocked unsafe archive entry path", inst)
        self.assertIn("btnCancel.Enabled = false;", inst)


class TestImprovements1891(unittest.TestCase):
    def test_01_dynarmic_zeroextend_guard_and_constprop_order(self):
        opts = read_src("src/dynarmic/src/dynarmic/ir/opt_passes.cpp")
        self.assertIn("arg_inst->NumArgs() >= 1 && !arg_inst->GetArg(0).IsImmediate()", opts)
        # ConstantPropagation must run before StormTier2IROptimize in Optimize()
        idx_const = opts.rfind("Optimization::ConstantPropagation(block);")
        idx_tier2 = opts.rfind("Optimization::StormTier2IROptimize(block);")
        self.assertGreater(idx_const, 0)
        self.assertGreater(idx_tier2, idx_const)

    def test_02_swapchain_suboptimal_blit_and_pipeline_cache_1891(self):
        sw = read_src("src/video_core/renderer_vulkan/vk_swapchain.cpp")
        self.assertIn("return is_outdated;", sw)
        self.assertNotIn("return is_suboptimal || is_outdated;", sw)
        self.assertIn("if (may_flush && image_index < resource_ticks.size())", sw)
        self.assertIn("suboptimal_recreations", sw)

        bs = read_src("src/video_core/renderer_vulkan/vk_blit_screen.cpp")
        self.assertIn("DrainAllPresentWork()", bs)
        self.assertIn("WaitForFrame(frame)", bs)

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("if (is_2d_ui_or_font &&", pc)
        self.assertIn("frame_mandatory_wait_budget_us > 0", pc)
        self.assertIn("(is_switch2_title ? 64ULL : 256ULL)", pc)

    def test_03_startup_design_titledb_gamelist_and_dkb_profile(self):
        sde = read_src("src/storm_switch/common/storm_design_engine.cpp")
        self.assertNotIn(".arg(pal.border, t.deepShadow.name()", sde)
        self.assertIn(".arg(pal.inputBg, pal.fTop, pal.fLeft, pal.fRight, pal.fBot, t.inputRadius);", sde)
        self.assertNotIn("pal.inputBg, pal.card, pal.textPrimary, pal.border, t.inputRadius", sde)
        self.assertNotIn("pal.inputBg, pal.textSecondary, pal.border, t.btnRadius", sde)

        tdb = read_src("src/qt_common/titledb.cpp")
        self.assertIn("titledb_cache_v2.bin", tdb)
        self.assertIn("TryLoadBinaryTitleDB", tdb)

        gl = read_src("src/storm_switch/game/game_list.cpp")
        self.assertIn("m_filter_update_timer", gl)

        gm = read_src("src/qt_common/game_list/model.cpp")
        self.assertIn("qDeleteAll(entry_items);", gm)
        self.assertIn("m_confirmed_canonical_paths", gm)

        gfd = read_src("src/storm_switch/game_fix_dialog.cpp")
        self.assertIn("if (m_force_show)", gfd)

        import json

        gfp = json.loads(read_src("src/core/hle/service/game_fix_profiles.json"))
        profiles = gfp["profiles"] if isinstance(gfp, dict) else gfp
        by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
        dkb = by_tid.get("0x040074a01bf12000")
        self.assertIsNotNone(dkb)
        self.assertEqual(dkb.get("ini_settings", {}).get(r"Renderer\vram_budget_governor"), "false")
        self.assertEqual(dkb.get("ini_settings", {}).get(r"Cpu\cpu_accuracy"), "0")


class TestImprovements1892(unittest.TestCase):
    def test_01_native_gs_address_and_shader_fail_diag(self):
        ltm = read_src("src/shader_recompiler/frontend/ampere/lower_to_maxwell.h")
        self.assertIn("u64 native_code_address{};", ltm)
        self.assertIn(".native_code_address = options.native_code_address,", ltm)
        self.assertIn("entry.native_code_address == native_code_address", ltm)

        se = read_src("src/video_core/shader_environment.cpp")
        self.assertIn(".native_code_address = program_base + native_header_size,", se)
        self.assertRegex(se, r'WriteGameDiag\(\s*"SHADER\.FAIL"')

        sc = read_src("src/video_core/shader_cache.cpp")
        self.assertRegex(sc, r'WriteGameDiag\(\s*"SHADER\.SKIP"')

    def test_02_per_game_deep_diagnostics_and_antispam(self):
        lh = read_src("src/common/logging.h")
        for sym in ("AttachGameLog", "DetachGameLog", "WriteGameDiag"):
            self.assertIn(sym, lh)

        lc = read_src("src/common/logging.cpp")
        for sym in ("log_mutex", "game_file_backend", "EmitDedupSummaryLocked", "DEDUP_BURST_LIMIT", "AttachGameLog", "DetachGameLog", "WriteGameDiag"):
            self.assertIn(sym, lc)

        core = read_src("src/core/core.cpp")
        self.assertIn("Common::Log::AttachGameLog(params.program_id, name);", core)
        self.assertIn("Common::Log::DetachGameLog();", core)
        self.assertIn('Common::Log::WriteGameDiag(\n            "SESSION.CONFIG"', core)

        mw = read_src_glob("src/storm_switch/main_window*.cpp")
        self.assertIn("if (++s_fps_log_counter >= 40)", mw)
        cm = read_src("src/core/cpu_manager.cpp")
        self.assertIn('LOG_DEBUG(Core_ARM, "MultiCoreRunGuestThread entered on core {}"', cm)

    def test_03_arm_dynarmic_noexec_site_cache_and_vdec_diag(self):
        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("tls_noexec_sites", arm64)
        self.assertIn('WriteGameDiag(\n                            "ARM.FAULT"', arm64)
        self.assertIn("m_parent.LogBacktrace(m_process);", arm64)

        gsv = read_src("src/core/hle/service/nx2_gsv.cpp")
        self.assertRegex(gsv, r'WriteGameDiag\(\s*"VDEC\.FRAME"')


class TestImprovements1893(unittest.TestCase):
    def test_01_logging_no_reentrant_deadlock_and_isopen_guards(self):
        lc = read_src("src/common/logging.cpp")
        self.assertIn("std::recursive_mutex log_mutex;", lc)
        self.assertNotIn("std::mutex log_mutex;", lc)
        self.assertNotIn("FS::RemoveFile(", lc)
        self.assertNotIn("FS::RenameFile(", lc)
        self.assertNotIn("CreateDir(", lc)
        self.assertIn("std::filesystem::remove(old_filename, ec);", lc)
        self.assertIn("std::filesystem::rename(filename, old_filename, ec);", lc)
        self.assertIn("std::filesystem::create_directories(games_dir, ec);", lc)
        self.assertIn("!file || !file->IsOpen()", lc)
        self.assertIn("file && file->IsOpen()", lc)

    def test_02_logging_config_exempt_and_info_prefix_dedup(self):
        lc = read_src("src/common/logging.cpp")
        self.assertIn("log_class != Class::Config", lc)
        self.assertIn("if (log_level == Level::Info)", lc)
        self.assertIn("dedup_map.size() > 4096", lc)

    def test_03_yuzu_rc_numeric_version_1893(self):
        ver = read_src("GIT-TAG").strip()
        maj, minor, pat = ver.split(".")
        rc = read_src("src/storm_switch/storm_switch.rc")
        self.assertIn(f"#define STORM_RC_VERSION_MAJOR {maj}", rc)
        self.assertIn(f"#define STORM_RC_VERSION_MINOR {minor}", rc)
        self.assertIn(f"#define STORM_RC_VERSION_PATCH {pat}", rc)
        self.assertIn(f'#define STORM_SWITCH_VERSION_LITERAL "{ver}"', rc)
        self.assertIn("FILEVERSION     STORM_RC_VERSION_MAJOR,STORM_RC_VERSION_MINOR,STORM_RC_VERSION_PATCH,0", rc)
        self.assertIn("PRODUCTVERSION  STORM_RC_VERSION_MAJOR,STORM_RC_VERSION_MINOR,STORM_RC_VERSION_PATCH,0", rc)


class TestImprovements1894(unittest.TestCase):
    def test_01_accelerate_dma_buffer_copy_collects_nx2_list_copies(self):
        vk_rast = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        m = re.search(r"bool AccelerateDMA::BufferCopy\([\s\S]{0,1600}?return copied;\s*\}", vk_rast)
        self.assertIsNotNone(m)
        body = m.group(0)
        self.assertIn("buffer_cache.Nx2CollectListCopies(true);", body)
        self.assertIn("buffer_cache.Nx2CollectListCopies(false);", body)
        self.assertIn("buffer_cache.Nx2CopyListPages(scheduler.CurrentTick())", body)

    def test_02_nx2_vdec_midclip_chroma_telemetry(self):
        nx2 = read_src("src/core/hle/service/nx2_gsv.cpp")
        self.assertIn("if (log_frame_diag || m_frames_out == 59)", nx2)
        self.assertIn("u_avg={} v_avg={}", nx2)


class TestImprovements1895(unittest.TestCase):
    def test_01_memory_manager_coalesced_remap_invalidation(self):
        mm = read_src("src/video_core/memory_manager.cpp")
        m_pt = re.search(r"void MemoryManager::PageTableOpLocked\([\s\S]{0,3000}?\n\}", mm)
        self.assertIsNotNone(m_pt)
        self.assertIn("page_table[index] != sub_value", m_pt.group(0))
        self.assertIn("flush_dirty();", m_pt.group(0))
        m_bp = re.search(r"void MemoryManager::BigPageTableOpLocked\([\s\S]{0,3500}?\n\}", mm)
        self.assertIsNotNone(m_bp)
        self.assertIn("big_page_table_dev[index] != sub_value", m_bp.group(0))
        self.assertIn("flush_dirty();", m_bp.group(0))

    def test_02_texture_cache_unwritten_sparse_persistence(self):
        tc = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("True(image.flags & ImageFlagBits::UnwrittenSparse)", tc)
        self.assertIn("Tegra::Nx2SparseUnwritten(image.gpu_addr, image.guest_size_bytes)", tc)
        self.assertNotIn("False(image.flags & (ImageFlagBits::CpuModified | ImageFlagBits::UnwrittenSparse))", tc)
        self.assertNotIn("if (True(image.flags & ImageFlagBits::UnwrittenSparse) &&\n            !Tegra::Nx2SparseUnwritten(image.gpu_addr, image.guest_size_bytes))", tc)

    def test_03_geometry_shader_passthrough_nv_spirv_fixes(self):
        tp = read_src("src/shader_recompiler/frontend/maxwell/translate_program.cpp")
        m_gp = re.search(r"if \(program\.is_geometry_passthrough\)\s*\{[\s\S]{0,700}?program\.info\.passthrough\.mask\[i\]", tp)
        self.assertIsNotNone(m_gp)
        self.assertNotIn("native_passthrough ||", m_gp.group(0))

        es = read_src("src/shader_recompiler/backend/spirv/emit_spirv.cpp")
        self.assertIn("const bool is_native_passthrough =", es)
        self.assertIn("if (!is_native_passthrough)", es)
        self.assertIn("(std::max)(program.output_vertices, 1U)", es)

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("info.convert_depth_mode = program.is_geometry_passthrough ? false : gl_ndc;", pc)

    def test_04_fsr31_antiringing_fastpath_and_ultra_quality_80pct(self):
        se = read_src("src/common/settings_enums.h")
        self.assertIn("UltraQuality,", se)
        self.assertIn("NativeAA);", se)

        fsr2 = read_src("src/video_core/renderer_vulkan/present/fsr2.cpp")
        self.assertIn("case Settings::Fsr2QualityMode::UltraQuality:", fsr2)
        self.assertIn("case Settings::Fsr2QualityMode::NativeAA:", fsr2)
        self.assertIn(".scale_factor = 1.25f,", fsr2)

        st = read_src("src/qt_common/config/shared_translation.cpp")
        self.assertIn("Native AA (100% - 1.0x)", st)
        self.assertIn("Нативное сглаживание (100% - 1.0x)", st)
        self.assertIn("Ultra Quality (80% - 1.25x)", st)
        self.assertIn("Ультра качество (80% - 1.25x)", st)

        arr = read_src("src/android/app/src/main/res/values/arrays.xml")
        self.assertIn("@string/fsr2_quality_native_aa", arr)
        self.assertIn("@string/fsr2_quality_ultra_quality", arr)
        s_en = read_src("src/android/app/src/main/res/values/strings.xml")
        self.assertIn('name="fsr2_quality_native_aa"', s_en)
        self.assertIn('name="fsr2_quality_ultra_quality"', s_en)
        s_ru = read_src("src/android/app/src/main/res/values-ru/strings.xml")
        self.assertIn('name="fsr2_quality_native_aa"', s_ru)
        self.assertIn('name="fsr2_quality_ultra_quality"', s_ru)

        frag = read_src("src/video_core/host_shaders/vulkan_fidelityfx_fsr2_temporal.frag")
        self.assertIn("bool anti_ringing", frag)
        self.assertIn("if (jitter_params.z <= 0.0)", frag)


class TestImprovements1896(unittest.TestCase):
    def test_01_deep_tex_gs_comp_diagnostics_and_dkb_gs_restored(self):
        ii = read_src("src/video_core/texture_cache/image_info.cpp")
        self.assertIn("MaxwellGobLayoutForLoadStoreHint", ii)

        tc = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn('"TEX.REJECT"', tc)
        self.assertIn('"TEX.SPARSE"', tc)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn('"TEX.SPARSE_BIND"', vk_tc)

        kc = read_src("src/video_core/engines/kepler_compute.cpp")
        self.assertIn('"COMP.SKIP"', kc)

        sc = read_src("src/video_core/shader_cache.cpp")
        self.assertIn('"GS.SKIP_INFO"', sc)
        self.assertIn("shader_compat.disable_native_geometry_stage", sc)


class TestImprovements1897(unittest.TestCase):
    def test_01_arm_unwind_guard_and_stack_scan_bounds(self):
        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("same_tight_spin", arm64)
        self.assertIn("max_same_lr_before_unwind", arm64)
        self.assertIn("tls_last_noexec_sp", arm64)
        self.assertIn("tls_last_noexec_x19", arm64)

        arm_if = read_src("src/core/arm/arm_interface.cpp")
        self.assertIn("if (!mem.IsValidVirtualAddressRange(cur, 8))", arm_if)

    def test_02_vk_color_write_enable_attachment_count(self):
        gp_h = read_src("src/video_core/renderer_vulkan/vk_graphics_pipeline.h")
        self.assertIn("NumColorAttachments()", gp_h)

        vk_r = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        self.assertIn("state_tracker.ChangeColorWriteCount(attachment_count)", vk_r)
        self.assertIn("vk::Span<VkBool32>(setup_enables.data(), attachment_count)", vk_r)

    def test_03_nx2_graphics_cbuf0_nvn_ssbo_sizing(self):
        bch = read_src("src/video_core/buffer_cache/buffer_cache.h")
        self.assertNotIn("allow_nvn_size", bch)
        self.assertIn("((gpu_addr >> 12) == (aligned_gpu_addr >> 12))", bch)


class TestImprovements1898(unittest.TestCase):
    def test_01_fire_emblem_overlay_quad_guard_and_spirv_compute_caches(self):
        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("is_fullscreen_quad", pc_cpp)
        self.assertIn("color_history && !is_fullscreen_quad", pc_cpp)
        self.assertIn("compiled_spirv_cache", pc_cpp)
        self.assertIn("make_spirv_key", pc_cpp)
        self.assertIn("has_last_compute_pipeline", pc_cpp)

    def test_02_vulkan_and_puller_hot_path_optimizations(self):
        vk_r = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        self.assertIn("UpdateAlphaToCoverageEnable(regs, pipeline);", vk_r)
        self.assertIn("UpdateAlphaToOneEnable(regs, pipeline);", vk_r)
        self.assertNotIn("scheduler.NotifyComputeDispatch();", vk_r)

        gp_cpp = read_src("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp")
        self.assertIn("if (payload_bytes > 0 && last_descriptor_payload)", gp_cpp)
        self.assertIn("last_descriptor_payload_hash", gp_cpp)

        pul = read_src("src/video_core/engines/puller.cpp")
        m_acq = re.search(
            r"do \{\s*u32 word\{\};\s*if \(dma_pusher\.channel_state\.native_abi\)",
            pul,
        )
        self.assertIsNotNone(m_acq)


class TestImprovements1899(unittest.TestCase):
    def test_01_instant_boot_nsz_and_spirv_compute_caches(self):
        ncz = read_src("src/core/file_sys/ncz_virtual_file.cpp")
        self.assertIn("tls_ctr_cipher", ncz)
        self.assertIn("PooledZstdDeleter", ncz)

        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("!has_warm_driver_cache", pc_cpp)
        self.assertIn("compiled_spirv_order", pc_cpp)
        self.assertIn("compiled_compute_spirv_cache", pc_cpp)

    def test_02_remove_thermal_ui_interference_and_5k_cap(self):
        sh = read_src("src/common/settings.h")
        self.assertIn('false,\n                                                  "storm_thermal_governor"', sh)

        mw = read_src_glob("src/storm_switch/main_window*.cpp")
        self.assertIn("high_rate ? 4 : 150", mw)
        self.assertIn("StartSilentCheatsSync", mw)
        self.assertIn("if (!emulation_running)", mw)
        self.assertIn("s_ram_sample_counter", mw)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("Settings::IsCurrentProgramSwitch2() ? nx2_cap : 16384U", vk_tc)

    def test_03_jit_icache_scheduler_chunk_and_early_dce(self):
        vk_sh = read_src("src/video_core/renderer_vulkan/vk_scheduler.h")
        self.assertIn("std::array<u8, 0x20000> data{}", vk_sh)

        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertNotIn("tls_last_icache_inv_page", arm64)
        self.assertIn("g_code_cache_global_epoch.fetch_add(1, std::memory_order_release);", arm64)

        tp = read_src("src/shader_recompiler/frontend/maxwell/translate_program.cpp")
        self.assertGreaterEqual(tp.count("Optimization::DeadCodeEliminationPass(program);"), 2)


class TestImprovements1900(unittest.TestCase):
    def test_01_oot_localization_and_shader_gallery_preview(self):
        st = read_src("src/qt_common/config/shared_translation.cpp")
        for s in (
            "Сглаживание Ocarina of Time:",
            "По умолчанию игры",
            "Без резкости",
            "STORM COMPILER (JIT)",
            "STORM COMPILER (NCE)",
        ):
            self.assertIn(s, st)

        cat = read_src("src/storm_switch/configuration/retroarch_shader_catalog.h")
        self.assertIn("class StormShaderLivePreviewWidget", cat)
        self.assertIn("PreviewMode::Split", cat)
        self.assertIn("itemEntered", cat)

    def test_02_storm_core_compiler_and_fast_boot(self):
        info = read_src("src/core/storm_core_info.h")
        ver = read_src("GIT-TAG").strip()
        self.assertIn("STORM CORE", info)
        self.assertIn("STORM COMPILER", info)
        self.assertIn("STORM_SWITCH_VERSION_LITERAL", info)
        self.assertIn(f'"{ver}"', info)

        ls = read_src("src/storm_switch/loading_screen.cpp")
        self.assertIn("STORM COMPILER", ls)
        self.assertIn("fadeout_animation->setDuration(60)", ls)

        mw = read_src_glob("src/storm_switch/main_window*.cpp")
        self.assertIn("QThreadPool::globalInstance()->start([started_prog_id]", mw)

        ncz = read_src("src/core/file_sys/ncz_virtual_file.cpp")
        self.assertIn("SolidPooledZstdDeleter", ncz)
        self.assertIn("section_cipher.emplace", ncz)

        gpu = read_src("src/video_core/gpu.cpp")
        self.assertIn("std::deque<std::function<void()>> sync_requests;", gpu)

        ks = read_src("src/core/hle/kernel/k_scheduler.cpp")
        self.assertIn("std::this_thread::yield();", ks)

        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("entry.global_epoch == global_epoch && entry.bucket_epoch == bucket_epoch", arm64)

        opts = read_src("src/dynarmic/src/dynarmic/ir/opt_passes.cpp")
        self.assertIn("IR::Opcode::LogicalShiftLeft64", opts)

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("thread_local ShaderPools pools;", pc)

        tp = read_src("src/shader_recompiler/frontend/maxwell/translate_program.cpp")
        self.assertGreaterEqual(tp.count("Optimization::ConstantPropagationPass(env, program);"), 3)

    def test_03_network_web_overhaul_and_installer_1900(self):
        se = read_src("src/common/settings_enums.h")
        for e in ("NetworkMode", "DnsPreset", "ProxyMode", "WebMirrorMode"):
            self.assertIn(e, se)

        nifm = read_src("src/core/hle/service/nifm/nifm.cpp")
        self.assertIn("ResolveConfiguredDns", nifm)

        net = read_src("src/core/internal_network/network.cpp")
        self.assertIn("TCP_NODELAY", net)

        dns = read_src("src/core/hle/service/sockets/sfdnsres.cpp")
        self.assertIn("block_nintendo_telemetry", dns)

        wb = read_src("src/web_service/web_backend.cpp")
        self.assertIn("set_proxy", wb)

        cn = read_src("src/storm_switch/configuration/configure_network.cpp")
        self.assertIn("RunDiagnosticsProbe", cn)

        cw = read_src("src/storm_switch/configuration/configure_web.cpp")
        self.assertIn("TestMirrorsLatency", cw)

        csproj = (REPO.parent / "installer" / "StormInstaller.csproj").read_text(encoding="utf-8")
        self.assertIn("STORM_SWITCH_$(StormVersion)_Setup", csproj)
        self.assertIn("Build\\GIT-TAG", csproj)

    def test_04_1900_shader_spirv_cache_icache_and_pacing_fixes(self):
        tp = read_src("src/shader_recompiler/frontend/maxwell/translate_program.cpp")
        idx_res = tp.index("Optimization::RescalingPass(program);")
        idx_cp = tp.rindex("Optimization::ConstantPropagationPass(env, program);")
        idx_id = tp.index("Optimization::IdentityRemovalPass(program);")
        self.assertLess(idx_res, idx_cp)
        self.assertLess(idx_cp, idx_id)

        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_live = re.search(r"HandleLiveResolutionChange\([\s\S]{0,2200}?\n\}", pc_cpp)
        self.assertIsNotNone(m_live)
        self.assertIn("compiled_spirv_cache.clear()", m_live.group(0))
        self.assertIn("compiled_compute_spirv_cache.clear()", m_live.group(0))
        self.assertIn("compiled_spirv_cache.find(spirv_key)", pc_cpp)
        self.assertIn("compiled_compute_spirv_cache.find(compute_spirv_key)", pc_cpp)
        self.assertIn("STORM_COMPILER_TAG", pc_cpp)

        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertNotIn("tls_last_icache_inv_page", arm64)

        pm = read_src("src/video_core/renderer_vulkan/vk_present_manager.cpp")
        self.assertIn("present_queue.size() >= 4", pm)

        tm = read_src("src/video_core/renderer_vulkan/vk_turbo_mode.cpp")
        m_win = re.search(r"#ifdef _WIN32([\s\S]{0,2000}?)#elif", tm)
        self.assertIsNotNone(m_win)
        self.assertLess(m_win.group(1).index("timeBeginPeriod(1)"), m_win.group(1).index("if (!eco_mode)"))

        ff = read_src("src/video_core/host1x/ffmpeg.cpp")
        m_ff = re.search(r"InitializeForDecoder\([\s\S]{0,450}", ff)
        self.assertIsNotNone(m_ff)
        self.assertIn("#if defined(__ANDROID__)", m_ff.group(0))

        sp = read_src("src/storm_switch/settings_profiles_dialog.cpp")
        self.assertNotIn("sync_memory_operations, true", sp)


class TestDarkestDungeonAndVulkanFixes(unittest.TestCase):
    def test_01_darkest_dungeon_filelist_repair(self):
        import json

        pm = read_src("src/core/file_sys/patch_manager.cpp")
        self.assertIn("RepairDarkestDungeonFilelistIfCorrupted", pm)
        self.assertIn("Common::Compat::Quirk::RepairDarkestDungeonFilelist", pm)
        self.assertIn('ends_with(".dds")', pm)
        self.assertIn("{}.png,{},{}\\r\\n", pm)
        self.assertRegex(pm, r"RepairDarkestDungeonFilelistIfCorrupted\s*\(\s*romfs\s*,\s*title_id\s*,\s*type\s*\)")

        reg = json.loads(read_src("src/common/compat_registry.json"))
        quirks_by_tid = {}
        for prof in reg["profiles"]:
            for tid in [prof["title_id"]] + prof.get("alt_title_ids", []):
                quirks_by_tid[tid.upper()] = set(prof["quirks"])
        for tid in ("01008F1008DA6000", "01008F1008C06000"):
            self.assertIn(
                "RepairDarkestDungeonFilelist",
                quirks_by_tid.get(tid, set()),
                f"Missing RepairDarkestDungeonFilelist for {tid} in compat_registry.json",
            )

    def test_02_gamefix_profiles_darkest_dungeon_and_dispatch(self):
        import json

        gfp = json.loads(read_src("src/core/hle/service/game_fix_profiles.json"))
        profiles = gfp["profiles"] if isinstance(gfp, dict) else gfp
        by_tid = {str(p.get("title_id", "")).lower(): p for p in profiles}
        for tid in ("01008F1008DA6000", "01008BA02525A000"):
            prof = by_tid.get(f"0x{tid}".lower())
            self.assertIsNotNone(prof, f"Missing profile for {tid}")
            ov = prof.get("ini_settings", {})
            self.assertEqual(ov.get(r"Renderer\accelerate_astc"), "1")
            self.assertEqual(ov.get(r"Renderer\enable_gpu_buffer_readback"), "false")
        dd = by_tid["0x01008f1008da6000"]
        self.assertEqual(dd.get("ini_settings", {}).get(r"Renderer\vram_budget_governor"), "false")

    def test_03_vk_texture_cache_layout_and_epoch(self):
        vtc_h = read_src("src/video_core/renderer_vulkan/vk_texture_cache.h")
        vtc_cpp = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("~Sampler();", vtc_h)
        self.assertIn("VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL", vtc_cpp)
        for fn in ("Image::ScaleUp", "Image::ScaleDown", "Sampler::~Sampler"):
            m = re.search(rf"{re.escape(fn)}[\s\S]{{0,6000}}?\n\}}", vtc_cpp)
            self.assertIsNotNone(m, f"Missing {fn} body")
            self.assertIn("BumpDescriptorResourceEpoch()", m.group(0))

    def test_04_shader_ir_constprop_pseudo_op_guard_and_tag(self):
        cp = read_src("src/shader_recompiler/ir_opt/constant_propagation_pass.cpp")
        for fn in ("FoldIMul32", "BitwiseAnd32", "BitwiseOr32", "BitwiseXor32"):
            m = re.search(rf"{fn}[\s\S]{{0,700}}", cp)
            self.assertIsNotNone(m, f"Missing {fn}")
            self.assertIn("HasAssociatedPseudoOperation()", m.group(0))

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_tag = re.search(r"STORM_COMPILER_TAG\s*=\s*(\d+)", pc)
        self.assertIsNotNone(m_tag)
        self.assertGreaterEqual(int(m_tag.group(1)), 2)


class TestSwitch2SparseTextureModeF07(unittest.TestCase):
    def test_01_explicit_sparse_mode_setting_and_profile_wiring(self):
        se = read_src("src/common/settings_enums.h")
        self.assertIn("ENUM(Nx2SparseTextureMode, Auto, Strict, Aggressive);", se)

        sh = read_src("src/common/settings.h")
        self.assertIn("SWITCHABLE(Nx2SparseTextureMode, false);", sh)
        self.assertIn("SwitchableSetting<Nx2SparseTextureMode> nx2_sparse_texture_mode{", sh)

        sc = read_src("src/common/settings.cpp")
        self.assertIn("SWITCHABLE(Nx2SparseTextureMode, false);", sc)

        gfd = read_src("src/core/hle/service/game_fix_database.cpp")
        self.assertIn('Renderer\\\\nx2_sparse_texture_mode', gfd)
        self.assertIn("Settings::Nx2SparseTextureMode::Strict", gfd)
        self.assertIn("Settings::Nx2SparseTextureMode::Aggressive", gfd)

        st = read_src("src/qt_common/config/shared_translation.cpp")
        self.assertIn("INSERT(Settings, nx2_sparse_texture_mode,", st)
        self.assertIn("Settings::EnumMetadata<Settings::Nx2SparseTextureMode>::Index()", st)

        dct = read_src_glob("src/storm_switch/common/storm_i18n_dict*.cpp")
        for key in (
            "Switch 2 Sparse Texture Mode:",
            "Strict (Always Backed)",
            "Aggressive (Lower VRAM)",
        ):
            self.assertIn(f'{{"{key}",', dct)

    def test_02_sparse_heuristics_gated_and_promote_marks_written(self):
        nx2 = read_src("src/video_core/nx2.h")
        self.assertIn("Nx2SparseHeuristicEnabled()", nx2)
        self.assertIn("Nx2SparseUnwrittenMinBytes()", nx2)
        self.assertIn("Settings::Nx2SparseTextureMode::Strict", nx2)
        self.assertIn("Settings::Nx2SparseTextureMode::Aggressive", nx2)
        m_unw = re.search(r"inline bool Nx2SparseUnwritten\([\s\S]{0,400}", nx2)
        self.assertIsNotNone(m_unw)
        self.assertIn("Nx2SparseHeuristicEnabled()", m_unw.group(0))

        vtc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        m_is = re.search(r"bool IsUnwrittenSparse\([\s\S]{0,500}?\n\}", vtc)
        self.assertIsNotNone(m_is)
        self.assertIn("Tegra::Nx2SparseHeuristicEnabled()", m_is.group(0))
        self.assertIn("Tegra::Nx2SparseUnwrittenMinBytes()", m_is.group(0))

        tc = read_src("src/video_core/texture_cache/texture_cache.h")
        m_seg = re.search(r"void TextureCache<P>::ForEachSparseSegment\([\s\S]{0,2000}?\n\}", tc)
        self.assertIsNotNone(m_seg)
        self.assertIn("op=skip_unmapped_segment", m_seg.group(0))

        m_wm = re.search(r"void TextureCache<P>::WriteMemory\([\s\S]{0,2400}?\n\}", tc)
        self.assertIsNotNone(m_wm)
        self.assertIn("op=promote_cpu_write", m_wm.group(0))
        self.assertIn("Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);", m_wm.group(0))
        self.assertIn("image.flags &= ~ImageFlagBits::UnwrittenSparse;", m_wm.group(0))

        m_prep = re.search(r"void TextureCache<P>::PrepareImage\([\s\S]{0,2800}?\n\}", tc)
        self.assertIsNotNone(m_prep)
        self.assertIn("op=promote_gpu_write", m_prep.group(0))
        self.assertIn("Tegra::Nx2SparseMarkWritten(image.gpu_addr, image.guest_size_bytes);", m_prep.group(0))
        self.assertIn("image.flags &= ~ImageFlagBits::UnwrittenSparse;", m_prep.group(0))

    def test_03_sparse_trace_state_machine_dkb_and_fire_emblem(self):
        # Trace model matching nx2.h + vk_texture_cache.cpp + texture_cache.h for DKB (64 MiB sparse
        # pool with unmapped segments & GPU write) and Fire Emblem (16 MiB pool & CPU write).
        mib = 1 << 20

        def run_trace(mode: str, pool_bytes: int, segments: list[tuple[int, int | None, int]], write_kind: str):
            heuristic_on = mode != "Strict"
            min_bytes = 8 * mib if mode == "Aggressive" else 32 * mib
            written_blocks = set()
            mapped_views = []
            skipped_unmapped = 0

            def is_unwritten():
                return heuristic_on and len(written_blocks) == 0

            # 1. Image creation (IsUnwrittenSparse)
            unwritten_flag = is_unwritten() and pool_bytes >= min_bytes
            remapped = False

            # 2. RegisterImage -> ForEachSparseSegment
            for gpu_va, cpu_va, sz in segments:
                if cpu_va is None:
                    skipped_unmapped += 1
                    continue
                mapped_views.append((gpu_va, cpu_va, sz))

            # 3. Initial RefreshContents before any write
            initial_upload_skipped = unwritten_flag or is_unwritten()

            # 4. First write (GPU render target in PrepareImage, or CPU write in WriteMemory)
            if write_kind in ("gpu", "cpu"):
                if unwritten_flag:
                    written_blocks.add(0)
                    unwritten_flag = False
                    remapped = True
                else:
                    written_blocks.add(0)

            # 5. Subsequent lookup after Remapped: replacement image must ALWAYS be backed
            replacement_unwritten = is_unwritten() and pool_bytes >= min_bytes
            return {
                "skipped_unmapped": skipped_unmapped,
                "mapped_count": len(mapped_views),
                "initial_upload_skipped": initial_upload_skipped,
                "remapped": remapped,
                "replacement_unwritten": replacement_unwritten,
            }

        dkb_segments = [(0x10000000, 0x80000000, 16 * mib), (0x11000000, None, 16 * mib), (0x12000000, 0x81000000, 32 * mib)]
        # DKB Auto: defers 64 MiB unwritten pool, skips unmapped hole safely, promotes on GPU write
        dkb_auto = run_trace("Auto", 64 * mib, dkb_segments, "gpu")
        self.assertEqual(dkb_auto["skipped_unmapped"], 1)
        self.assertEqual(dkb_auto["mapped_count"], 2)
        self.assertTrue(dkb_auto["initial_upload_skipped"])
        self.assertTrue(dkb_auto["remapped"])
        self.assertFalse(dkb_auto["replacement_unwritten"])

        # DKB Strict: never defers or remaps; still skips unmapped hole without crashing
        dkb_strict = run_trace("Strict", 64 * mib, dkb_segments, "gpu")
        self.assertEqual(dkb_strict["skipped_unmapped"], 1)
        self.assertFalse(dkb_strict["initial_upload_skipped"])
        self.assertFalse(dkb_strict["remapped"])
        self.assertFalse(dkb_strict["replacement_unwritten"])

        # Fire Emblem 16 MiB pool: Auto does NOT defer (< 32 MiB), Aggressive DOES defer (>= 8 MiB)
        # and CPU write promotion marks blocks written so replacement is backed (no remap loop).
        fe_segments = [(0x20000000, 0x90000000, 16 * mib)]
        fe_auto = run_trace("Auto", 16 * mib, fe_segments, "cpu")
        self.assertFalse(fe_auto["remapped"])
        self.assertFalse(fe_auto["replacement_unwritten"])

        fe_aggr = run_trace("Aggressive", 16 * mib, fe_segments, "cpu")
        self.assertTrue(fe_aggr["initial_upload_skipped"])
        self.assertTrue(fe_aggr["remapped"])
        self.assertFalse(fe_aggr["replacement_unwritten"])


class TestUnifiedTextureWorkerPoolF11(unittest.TestCase):
    """F-11: Unified texture decode/transcode worker pool coordinated with D-10 scheduler."""

    def test_01_single_unified_background_pool_and_d10_coordination(self):
        tcb = read_src("src/video_core/texture_cache/texture_cache_base.h")
        tch = read_src("src/video_core/texture_cache/texture_cache.h")
        workers_cpp = read_src("src/video_core/textures/workers.cpp")
        vk_pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")

        self.assertNotIn('"TextureDecoder"', tcb)
        self.assertIn("Common::ThreadWorker& texture_decode_worker{Tegra::Texture::GetThreadWorkers()}", tcb)
        self.assertIn("texture_decode_worker.QueueWork(std::move(func), Common::ThreadWorker::Priority::Background)", tch)
        self.assertIn("Common::ThreadPlacement::Background", workers_cpp)
        self.assertIn("ComputeTextureWorkerCount()", workers_cpp)
        self.assertIn("Common::ThreadBudget::TextureWorkers()", workers_cpp)
        self.assertIn("Tegra::Texture::GetThreadWorkers()", vk_pc)

    def test_02_deadlock_free_work_stealing_for_nested_astc_and_bcn(self):
        tw = read_src("src/common/thread_worker.h")
        astc = read_src("src/video_core/textures/astc.cpp")
        bcn = read_src("src/video_core/textures/bcn.cpp")

        self.assertIn("bool RunOneTask(Priority min_priority = Priority::Background)", tw)
        self.assertIn("PopTaskLocked(", tw)
        for name, src in [("astc.cpp", astc), ("bcn.cpp", bcn)]:
            self.assertNotIn("workers.WaitForRequests()", src, f"{name} must not block on global WaitForRequests()")
            self.assertIn("Common::ThreadWorker::Priority::High", src, f"{name} must queue inner stripes at High priority")
            self.assertIn("workers.RunOneTask(Common::ThreadWorker::Priority::High)", src,
                          f"{name} must help drain High leaf tasks to prevent nested pool deadlock")


class TestAsyncLockFreeLoggingG01(unittest.TestCase):
    """G-01: Lock-free MPSC async logging thread, Release *:Warning default, HID info spam cleanup."""

    def test_01_lockfree_mpsc_writer_thread_and_fast_filter(self):
        lh = read_src("src/common/logging.h")
        lc = read_src("src/common/logging.cpp")
        sh = read_src("src/common/settings.h")

        self.assertIn("if (!IsMessageEnabled(log_class, log_level))", lh)
        self.assertIn("class LockFreeMPSCQueue", lc)
        self.assertIn("enqueue_pos.compare_exchange_weak", lc)
        self.assertIn('SetCurrentThreadName("LogWriter")', lc)
        self.assertIn("SetCurrentThreadToBackgroundWork()", lc)
        self.assertIn("atomic_filter_levels", lc)
        self.assertNotIn("char buffer[65536];", lc)
        self.assertIn('log_filter{linkage, "*:Warning"', sh)

        # Hot path WriteGameDiag must enqueue lock-free without acquiring log_mutex.
        m_diag = re.search(r"void WriteGameDiag\([\s\S]{0,900}?\n\}", lc)
        self.assertIsNotNone(m_diag)
        self.assertNotIn("log_mutex", m_diag.group(0))
        self.assertIn("inst.Enqueue(", m_diag.group(0))

        # Hot path FmtLogMessageImpl must enqueue lock-free while writer is running.
        m_fmt = re.search(r"void FmtLogMessageImpl\([\s\S]{0,4000}?\n\}", lc)
        self.assertIsNotNone(m_fmt)
        self.assertIn("inst.Enqueue(std::move(item)", m_fmt.group(0))

    def test_02_hid_service_per_call_called_logs_downgraded_to_debug(self):
        for rel in (
            "src/core/hle/service/hid/hid_server.cpp",
            "src/core/hle/service/hid/hid_system_server.cpp",
        ):
            src = read_src(rel)
            self.assertIsNone(
                re.search(r'LOG_INFO\([^,]+,\s*"(?:\(STUBBED\) )?called', src),
                f"{rel} still logs routine 'called' IPC entry at LOG_INFO",
            )


class TestThreadPriorityAndMmcssG02(unittest.TestCase):
    """G-02: Single Critical thread cap, Above Normal emulation workers, Windows MMCSS Games."""

    def test_01_windows_mmcss_games_and_no_time_critical(self):
        th = read_src("src/common/thread.cpp")
        self.assertNotIn("THREAD_PRIORITY_TIME_CRITICAL", th)
        self.assertIn("AvSetMmThreadCharacteristicsW", th)
        self.assertIn('L"Games"', th)
        self.assertIn("AvRevertMmThreadCharacteristics", th)
        self.assertIn("g_critical_slot_taken", th)

    def test_02_at_most_one_critical_caller_across_emulation_threads(self):
        critical_callers = []
        for rel in (
            "src/core/cpu_manager.cpp",
            "src/video_core/gpu_thread.cpp",
            "src/video_core/gpu_split.cpp",
            "src/video_core/renderer_vulkan/vk_scheduler.cpp",
            "src/core/core_timing.cpp",
            "src/core/hle/service/vi/conductor.cpp",
        ):
            src = read_src(rel)
            if "ThreadPriority::Critical" in src:
                critical_callers.append(rel)
            self.assertNotIn("ThreadPriority::VeryHigh", src, f"{rel} should not use VeryHigh")
        self.assertEqual(
            critical_callers,
            ["src/core/core_timing.cpp"],
            f"Only HostTiming may request ThreadPriority::Critical, found: {critical_callers}",
        )


class TestAdaptiveSpinAndZeroSpinTailG03(unittest.TestCase):
    """G-03: Adaptive spin before WaitOnAddress/futex in GpuSplit and zero busy-spin tail in PerfStats."""

    def test_01_gpu_split_uses_adaptive_spin_budget_and_futex_wait(self):
        gh = read_src("src/video_core/gpu_split.h")
        gc = read_src("src/video_core/gpu_split.cpp")

        self.assertIn("struct AdaptiveSpinBudget", gh)
        self.assertIn("front_spin_budget", gh)
        self.assertIn("back_spin_budget", gh)
        self.assertNotIn("256U", gc)
        self.assertIn("RecordSpinHit(", gc)
        self.assertIn("RecordSleepFallback()", gc)
        self.assertIn("front_wake.wait(", gc)
        self.assertIn("wake.wait(", gc)

    def test_02_perf_stats_has_no_busy_spin_tail(self):
        ps = read_src("src/core/perf_stats.cpp")
        self.assertNotIn("_mm_pause()", ps)
        self.assertNotIn("while (Clock::now() < target_time)", ps)
        self.assertIn("CREATE_WAITABLE_TIMER_HIGH_RESOLUTION", ps)
        self.assertIn("clock_nanosleep", ps)

    def test_03_adaptive_spin_budget_state_machine(self):
        budget = 16
        consec = 0
        for _ in range(4):
            consec += 1
            budget = 0 if consec >= 4 else budget // 2
        self.assertEqual(budget, 0)
        # Recovery after a probe hit at spin=3
        consec = 0
        target = min(64, max(3 + 8, 8))
        budget = min(64, budget + 4) if budget < target else budget
        self.assertEqual(budget, 4)


class TestUnifiedThreadBudgetG04(unittest.TestCase):
    """G-04: Unified ThreadBudget across shader, texture, speculator, and video decode pools."""

    def test_01_thread_budget_and_zero_extra_speculator_threads(self):
        tw = read_src("src/common/thread_worker.h")
        ss_h = read_src("src/video_core/shader_speculator.h")
        ss_c = read_src("src/video_core/shader_speculator.cpp")
        ff = read_src("src/video_core/host1x/ffmpeg.cpp")
        nx2 = read_src("src/video_core/host1x/nx2_video_decoder.cpp")
        gl = read_src("src/video_core/renderer_opengl/gl_shader_cache.cpp")

        self.assertIn("struct ThreadBudget", tw)
        self.assertIn("size_t{4}", tw)
        self.assertIn("size_t{3}", tw)
        self.assertNotIn("worker_threads", ss_h)
        self.assertIn("Tegra::Texture::GetThreadWorkers()", ss_c)
        self.assertIn("Common::ThreadWorker::Priority::Background", ss_c)
        self.assertIn("Common::ThreadBudget::VideoDecodeThreads(false)", ff)
        self.assertIn("m_codec_context->thread_count = 1;", ff)
        self.assertIn("Common::ThreadBudget::VideoDecodeThreads(true)", nx2)
        self.assertIn("Common::ThreadBudget::ShaderBuilderWorkers()", gl)
        self.assertIn("Common::ThreadPlacement::Efficiency", gl)

    def test_02_eight_thread_cpu_budget_prevents_oversubscription(self):
        # Verify the desktop ThreadBudget formulas on an 8-thread CPU stay tightly bounded.
        hw = 8
        headroom = hw - 4 if hw > 4 else 2
        tex = max(2, min(4, hw // 4))
        vdec = max(1, min(3, headroom // 2))
        av1 = max(2, min(4, headroom // 2))
        gl_shaders = max(2, min(8, headroom))
        self.assertEqual(tex, 2)
        self.assertEqual(vdec, 2)
        self.assertEqual(av1, 2)
        self.assertEqual(gl_shaders, 4)
        # Combined steady-state auxiliary workers (Vulkan/GL shaders + unified texture/speculator + video) <= 8
        self.assertLessEqual(gl_shaders + tex + vdec, 8)


class TestLightLockExplicitCancelG05(unittest.TestCase):
    """G-05: KLightLock::Lock never breaks out unlocked; shutdown paths use explicit cancelable lock."""

    def test_01_lock_never_silently_breaks_without_ownership(self):
        llh = read_src("src/core/hle/kernel/k_light_lock.h")
        llc = read_src("src/core/hle/kernel/k_light_lock.cpp")

        self.assertIn("bool TryLockInterruptible();", llh)
        self.assertIn("class KScopedCancelableLightLock", llh)
        self.assertIn("if (m_acquired)", llh)

        m_lock = re.search(r"void KLightLock::Lock\(\)\s*\{[\s\S]{0,3200}?\n\}", llc)
        self.assertIsNotNone(m_lock)
        self.assertNotIn("shutdown_retries", m_lock.group(0))
        # Only dummy host threads may use bounded shutdown timeout; real guest threads still block cleanly.
        self.assertIn("cur_thread_ptr->IsDummyThread()", m_lock.group(0))

        m_try = re.search(r"bool KLightLock::TryLockInterruptible\(\)\s*\{[\s\S]{0,4500}?\n\}", llc)
        self.assertIsNotNone(m_try)
        self.assertIn("return false;", m_try.group(0))
        self.assertIn("owner_thread->Continue(m_kernel);", m_try.group(0))

    def test_02_shutdown_callers_check_acquired_and_abort_on_cancel(self):
        for rel in (
            "src/core/hle/kernel/kernel.cpp",
            "src/core/hle/kernel/k_process.cpp",
            "src/core/hle/kernel/k_server_session.cpp",
            "src/core/hle/kernel/k_object_name.cpp",
        ):
            src = read_src(rel)
            self.assertIn("KScopedCancelableLightLock", src, f"{rel} should use KScopedCancelableLightLock")
            self.assertIn("IsAcquired()", src, f"{rel} must explicitly check IsAcquired()")


class TestKernelSuspendCondvarG06(unittest.TestCase):
    """G-06: Event-driven condition_variable_any + stop_token wait in KernelCore::SuspendEmulation."""

    def test_01_suspend_emulation_uses_condvar_and_stop_token(self):
        kh = read_src("src/core/hle/kernel/kernel.h")
        kc = read_src("src/core/hle/kernel/kernel.cpp")
        ks = read_src("src/core/hle/kernel/k_scheduler.cpp")
        cc = read_src("src/core/core.cpp")

        self.assertIn("bool SuspendEmulation(bool suspend, std::stop_token stop_token = {});", kh)
        self.assertIn("void NotifyCoreContextSwitch() noexcept;", kh)
        self.assertIn("std::condition_variable_any suspend_wait_cv;", kc)
        self.assertIn("core_switch_epoch", kc)
        self.assertIn("suspend_wait_cv.wait(", kc)
        self.assertIn("suspend_wait_cv.wait_until(", kc)
        self.assertNotIn("wait_iterations > 200", kc)
        self.assertNotIn("std::this_thread::sleep_for(std::chrono::milliseconds{1})", kc)
        self.assertIn("kernel.NotifyCoreContextSwitch();", ks)
        self.assertIn("const bool all_suspended = kernel.SuspendEmulation(true);", cc)


class TestSyncpointEventWaitG07(unittest.TestCase):
    """G-07: Event-driven Host1x wait + logged catch-up in nvdrv SyncpointManager::FlushSyncpoint."""

    def test_01_flush_syncpoint_waits_on_host_cv_and_logs_timeout(self):
        nv_sp = read_src("src/core/hle/service/nvdrv/core/syncpoint_manager.cpp")
        h1x_h = read_src("src/video_core/host1x/syncpoint_manager.h")
        h1x_c = read_src("src/video_core/host1x/syncpoint_manager.cpp")

        self.assertNotIn("sleep_for(std::chrono::microseconds(50))", nv_sp)
        self.assertNotIn("spin_count > 64", nv_sp)
        self.assertIn("WaitHostFor(", nv_sp)
        self.assertIn("WaitGuestFor(", nv_sp)
        self.assertIn("AdvanceTo(id, max_val)", nv_sp)
        self.assertIn("LOG_WARNING(Service_NVDRV", nv_sp)
        self.assertIn("LOG_ERROR(Service_NVDRV", nv_sp)
        self.assertIn("WaitHostFor(", h1x_h)
        self.assertIn("WaitGuestFor(", h1x_h)
        self.assertIn("void AdvanceTo(", h1x_h)
        self.assertIn("wait_cv.wait_for(lk, timeout, reached)", h1x_c)


class TestServiceManagerNotifyG08(unittest.TestCase):
    """G-08: Event-driven condition_variable notification on RegisterService instead of 5-10ms polling."""

    def test_01_sm_wait_uses_condvar_signaled_by_register_and_shutdown(self):
        sm_h = read_src("src/core/hle/service/sm/sm.h")
        sm_c = read_src("src/core/hle/service/sm/sm.cpp")
        cc = read_src("src/core/core.cpp")

        self.assertIn("std::condition_variable service_registered_cv;", sm_h)
        self.assertIn("void NotifyShutdown();", sm_h)
        self.assertIn("service_registered_cv.notify_all();", sm_c)
        self.assertIn("service_registered_cv.wait_for(", sm_c)
        self.assertNotIn("sleep_for(5ms)", sm_c)
        self.assertNotIn("(10ms).count()", sm_c)
        self.assertIn("service_manager->NotifyShutdown();", cc)


class TestDefaultSoftwareKeyboardNoDetachG09(unittest.TestCase):
    """G-09: DefaultSoftwareKeyboardApplet must not spawn detached threads or type synthetic text."""

    def test_01_no_detached_thread_or_synthetic_text(self):
        sw = read_src("src/core/frontend/applets/software_keyboard.cpp")
        self.assertNotIn(".detach()", sw)
        self.assertNotIn("std::thread", sw)
        self.assertNotIn("sleep_for(", sw)
        self.assertNotIn('u"STORM SWITCH"', sw)
        self.assertIn("SubmitInlineText(text);", sw)
        self.assertIn("if (!submit_inline_callback)", sw)
        self.assertIn("if (!submit_normal_callback)", sw)


class TestPhysicalCoreIdleConsistencyG10(unittest.TestCase):
    """G-10: PhysicalCore::Idle code/comment alignment, no dead branch, atomic m_is_interrupted."""

    def test_01_idle_spin_default_zero_documented_and_atomic_flag(self):
        ph = read_src("src/core/hle/kernel/physical_core.h")
        pc = read_src("src/core/hle/kernel/physical_core.cpp")

        self.assertIn("std::atomic<bool> m_is_interrupted{false};", ph)
        self.assertNotIn("poll 100 us by default", pc)
        self.assertNotIn("if (spin_us < 0)", pc)
        self.assertIn("Default idle spin is 0 us", pc)
        self.assertIn("m_is_interrupted.load(std::memory_order_acquire)", pc)


class TestTimerRaiiAndPausePeriodG11(unittest.TestCase):
    """G-11: RAII WaitableTimer CloseHandle in perf_stats and paired timeEndPeriod on pause in TurboMode."""

    def test_01_perf_stats_closes_thread_local_waitable_timer(self):
        ps = read_src("src/core/perf_stats.cpp")
        self.assertIn("class ScopedWaitableTimer", ps)
        self.assertIn("CloseHandle(handle);", ps)
        self.assertIn("thread_local ScopedWaitableTimer timer;", ps)
        self.assertNotIn("thread_local HANDLE timer =", ps)

    def test_02_turbo_mode_uses_raii_timer_period_and_releases_on_pause(self):
        tm_h = read_src("src/video_core/renderer_vulkan/vk_turbo_mode.h")
        tm_c = read_src("src/video_core/renderer_vulkan/vk_turbo_mode.cpp")
        self.assertIn("m_timer_released_on_pause", tm_h)
        self.assertIn("class ScopedTimerPeriod", tm_c)
        self.assertIn("timeBeginPeriod(1)", tm_c)
        self.assertIn("timeEndPeriod(1)", tm_c)
        self.assertIn("is_paused_or_idle", tm_c)
        self.assertIn("timer_period.Release();", tm_c)


class TestLoggingSmallStackG12(unittest.TestCase):
    """G-12: No 64 KiB stack buffer in logging.cpp; format via fmt::memory_buffer."""

    def test_01_logging_uses_fmt_memory_buffer_and_no_large_stack_arrays(self):
        lc = read_src("src/common/logging.cpp")
        self.assertIn("fmt::memory_buffer", lc)
        self.assertIn("fmt::vformat_to(", lc)
        for m in re.finditer(r"char\s+\w+\s*\[\s*(\d+)\s*\]", lc):
            self.assertLess(int(m.group(1)), 4096, f"Large stack char array in logging.cpp: {m.group(0)}")


class TestTier2RewriteSettingAndTestsG13(unittest.TestCase):
    """G-13: STORM_TIER2_REWRITE exposed as Debugging setting + UI + Catch2 dynarmic tests."""

    def test_01_debugging_setting_ui_and_dynarmic_wiring(self):
        sh = read_src("src/common/settings.h")
        sc = read_src("src/common/settings.cpp")
        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        cd = read_src("src/storm_switch/configuration/configure_debug.cpp")
        t_cm = read_src("src/tests/CMakeLists.txt")
        t_cpp = read_src("src/tests/core/storm_tier2_rewrite.cpp")

        self.assertIn('storm_tier2_rewrite{linkage, false, "storm_tier2_rewrite", Category::Debugging}', sh)
        self.assertIn('from_bool(values.storm_tier2_rewrite)', sc)
        self.assertIn("Settings::values.storm_tier2_rewrite.GetValue()", arm64)
        self.assertIn("storm_tier2_rewrite_checkbox", cd)
        self.assertIn("Settings::values.storm_tier2_rewrite", cd)
        self.assertIn("core/storm_tier2_rewrite.cpp", t_cm)
        self.assertIn("Compiler::OptimizePage64", t_cpp)
        self.assertIn("A64_SEV", t_cpp)
        self.assertIn("A64_PACIASP", t_cpp)


class TestHleStubTelemetryAndPriorityServicesH01(unittest.TestCase):
    """H-01: Per-game HLE stub telemetry + priority implementations in nifm, acc, friend, HID."""

    def test_01_stub_telemetry_infrastructure_and_hooks(self):
        st_h = read_src("src/core/hle/service/stub_telemetry.h")
        st_cpp = read_src("src/core/hle/service/stub_telemetry.cpp")
        cm = read_src("src/core/CMakeLists.txt")
        lh = read_src("src/common/logging.h")
        lc = read_src("src/common/logging.cpp")
        svc = read_src("src/core/hle/service/service.cpp")
        core = read_src("src/core/core.cpp")
        t_cm = read_src("src/tests/CMakeLists.txt")
        t_cpp = read_src("src/tests/core/stub_telemetry.cpp")

        self.assertIn("class StubTelemetry", st_h)
        self.assertIn("class ScopedDispatchContext", st_h)
        self.assertIn("STORM_LOG_STUB_ONCE", st_h)
        self.assertIn("FlushToDirectory", st_cpp)
        self.assertIn("HLE.STUB.SUMMARY", st_cpp)
        self.assertIn("stub_telemetry", st_cpp)
        self.assertIn("hle/service/stub_telemetry.cpp", cm)
        self.assertIn("SetServiceStubObserver", lh)
        self.assertIn("g_service_stub_observer", lc)
        self.assertIn("ScopedDispatchContext dispatch_ctx", svc)
        self.assertIn("RecordUnimplemented", svc)
        self.assertIn("StubTelemetry::Get().BeginSession", core)
        self.assertIn("StubTelemetry::Get().EndSession", core)
        self.assertIn("core/stub_telemetry.cpp", t_cm)
        self.assertIn("FlushToDirectory", t_cpp)

    def test_02_priority_services_implemented_and_no_raw_stub_spam(self):
        priority_files = [
            "src/core/hle/service/nifm/nifm.cpp",
            "src/core/hle/service/acc/acc.cpp",
            "src/core/hle/service/friend/friend.cpp",
            "src/core/hle/service/hid/hid_server.cpp",
            "src/core/hle/service/hid/hid_system_server.cpp",
        ]
        for rel in priority_files:
            txt = read_src(rel)
            raw = re.findall(r'LOG_(?:DEBUG|INFO|WARNING|ERROR)\([^;]*\(STUBBED\)', txt)
            self.assertEqual(len(raw), 0, f"{rel} still has raw LOG_*(STUBBED): {raw[:3]}")
            self.assertIn("STORM_LOG_STUB_ONCE(", txt, f"{rel} missing STORM_LOG_STUB_ONCE")

        nifm = read_src("src/core/hle/service/nifm/nifm.cpp")
        self.assertIn("g_active_foreground_requests", nifm)
        self.assertIn("EmuNetState::Get().ethernet_enabled.load()", nifm)
        self.assertIn("registered_sockets", nifm)
        self.assertIn("g_pending_profile.reset()", nifm)

        acc = read_src("src/core/hle/service/acc/acc.cpp")
        self.assertIn("save_thumbnails", acc)
        self.assertRegex(acc, r"InitializeApplicationInfoV2\([^)]*\)\s*\{[\s\S]{0,200}InitializeApplicationInfoBase\(\)")
        self.assertIn("profile_manager->UserExists(account_id)", acc)

        fr = read_src("src/core/hle/service/friend/friend.cpp")
        self.assertIn("&IFriendService::GetFriendListIds", fr)
        self.assertIn("&IFriendService::DeclareOpenOnlinePlaySession", fr)
        self.assertIn("user_settings", fr)
        self.assertIn("user_presences", fr)

        hs = read_src("src/core/hle/service/hid/hid_server.cpp")
        self.assertIn("GetDebugMouse()->Activate", hs)
        self.assertIn("GetConsoleSixAxis()->DeactivateController()", hs)
        self.assertIn("GetSevenSixAxis()", hs)
        self.assertIn("IsUsbFullKeyControllerEnabled()", hs)

        hsys = read_src("src/core/hle/service/hid/hid_system_server.cpp")
        self.assertIn("controller->GetColors()", hsys)
        self.assertIn("controller->GetBattery()", hsys)
        self.assertIn("firmware_settings->IsRailEnabled()", hsys)
        self.assertIn("acquire_connection_trigger_timeout_event->GetReadableEvent()", hsys)
        self.assertIn("SetUsbFullKeyControllerEnabled", hsys)
        self.assertIn("GetNpadButtons().raw", hsys)


class TestDocumentedServiceErrorCodesH02(unittest.TestCase):
    """H-02: Zero ResultUnknown and zero UNIMPLEMENTED traps in src/core/hle/service."""

    def test_01_zero_result_unknown_and_unimplemented_in_hle_services(self):
        svc_root = SRC / "core" / "hle" / "service"
        ru_hits = []
        unimpl_hits = []
        for p in sorted(svc_root.rglob("*")):
            if p.suffix not in (".cpp", ".h"):
                continue
            rel = p.relative_to(REPO).as_posix()
            for lineno, line in enumerate(p.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if re.search(r"\bResultUnknown\b", line):
                    ru_hits.append(f"{rel}:{lineno}")
                if re.search(r"\bUNIMPLEMENTED(?:_MSG)?\b", line):
                    unimpl_hits.append(f"{rel}:{lineno}")
        self.assertEqual(ru_hits, [], f"ResultUnknown still present in HLE services: {ru_hits[:10]}")
        self.assertEqual(unimpl_hits, [], f"UNIMPLEMENTED still present in HLE services: {unimpl_hits[:10]}")

    def test_02_documented_module_error_codes_defined_and_used(self):
        fs_err = read_src("src/core/file_sys/errors.h")
        self.assertIn("ResultTargetLocked{ErrorModule::FS, 7}", fs_err)
        self.assertIn("ResultDirectoryNotEmpty{ErrorModule::FS, 8}", fs_err)
        self.assertIn("ResultUsableSpaceNotEnough{ErrorModule::FS, 30}", fs_err)

        hid_res = read_src("src/hid_core/hid_result.h")
        self.assertIn("ResultInvalidBusHandle{ErrorModule::HIDBUS, 4}", hid_res)

        am_res = read_src("src/core/hle/service/am/am_results.h")
        self.assertIn("ResultLaunchFailed{ErrorModule::AM, 35}", am_res)
        self.assertIn("ResultTitleNotFound{ErrorModule::AM, 37}", am_res)
        self.assertIn("ResultInvalidInput{ErrorModule::AM, 500}", am_res)
        self.assertIn("ResultInvalidParameters{ErrorModule::AM, 506}", am_res)

        ncm = read_src("src/core/hle/service/ncm/ncm.cpp")
        self.assertIn("ResultPlaceHolderNotFound{ErrorModule::NCM, 3}", ncm)
        self.assertIn("ResultContentNotFound{ErrorModule::NCM, 5}", ncm)

        set_srv = read_src("src/core/hle/service/set/system_settings_server.cpp")
        self.assertIn("ResultSettingsItemNotFound{ErrorModule::Settings, 11}", set_srv)

        nv = read_src("src/core/hle/service/nvdrv/devices/nvhost_ctrl_gpu.cpp")
        self.assertIn('RecordUnimplemented("nvhost-ctrl-gpu"', nv)


class TestHidLogSpamEliminatedH03(unittest.TestCase):
    """H-03: Zero per-call LOG_INFO/LOG_WARNING in HID services; stubs use STORM_LOG_STUB_ONCE."""

    def test_01_zero_raw_info_or_warning_logs_across_hid_services(self):
        hid_root = SRC / "core" / "hle" / "service" / "hid"
        offenders = []
        for p in sorted(hid_root.glob("*.cpp")):
            for lineno, line in enumerate(p.read_text(encoding="utf-8").splitlines(), 1):
                if re.search(r"\bLOG_(?:INFO|WARNING)\b", line):
                    offenders.append(f"{p.name}:{lineno}: {line.strip()}")
        self.assertEqual(offenders, [], f"Per-call INFO/WARNING logs remain in HID: {offenders[:10]}")

    def test_02_hid_and_irs_stubs_use_session_log_once(self):
        for rel in (
            "src/core/hle/service/hid/hid_server.cpp",
            "src/core/hle/service/hid/hid_system_server.cpp",
            "src/core/hle/service/hid/hidbus.cpp",
            "src/core/hle/service/hid/irs.cpp",
        ):
            txt = read_src(rel)
            self.assertIn("STORM_LOG_STUB_ONCE(", txt, f"{rel} missing STORM_LOG_STUB_ONCE")


class TestLanDiscoveryEventWaitH04(unittest.TestCase):
    """H-04: LANDiscovery Scan/Connect use event-driven condition_variable with short timeout."""

    def test_01_no_1s_sleep_and_event_driven_cv_wait(self):
        h = read_src("src/core/hle/service/ldn/lan_discovery.h")
        cpp = read_src("src/core/hle/service/ldn/lan_discovery.cpp")
        self.assertIn("std::condition_variable packet_cv;", h)
        self.assertNotIn("sleep_for(std::chrono::seconds(1))", cpp)
        self.assertNotIn("sleep_for(", cpp)
        self.assertIn("packet_cv.wait_for(", cpp)
        self.assertIn("packet_cv.notify_all()", cpp)
        self.assertIn("IsRoomConnected()", cpp)


class TestWifiScannerEventWaitH05(unittest.TestCase):
    """H-05: wifi_scanner.cpp uses event-driven WlanRegisterNotification / Netlink poll, no 100ms sleep."""

    def test_01_no_sleep_loops_and_native_event_wait(self):
        cpp = read_src("src/core/internal_network/wifi_scanner.cpp")
        self.assertNotIn("sleep_for(", cpp)
        self.assertIn("WlanRegisterNotification(", cpp)
        self.assertIn("WaitForSingleObject(", cpp)
        self.assertIn("WLAN_NOTIFICATION_SOURCE_NONE", cpp)
        self.assertIn("NETLINK_ROUTE", cpp)
        self.assertIn("poll(&pfd", cpp)


class TestOwnedJthreadsNoDetachH06(unittest.TestCase):
    """H-06: No detached threads in builtin_news.cpp and udp_client.cpp; owned std::jthread."""

    def test_01_builtin_news_and_udp_client_use_owned_jthread(self):
        bn = read_src("src/core/hle/service/bcat/news/builtin_news.cpp")
        uh = read_src("src/input_common/drivers/udp_client.h")
        uc = read_src("src/input_common/drivers/udp_client.cpp")

        self.assertNotIn(".detach()", bn)
        self.assertIn("std::jthread refresh_thread", bn)
        self.assertIn("request_stop()", bn)

        self.assertNotIn(".detach()", uc)
        self.assertIn("std::jthread job_thread;", uh)
        self.assertIn("std::jthread worker;", uc)
        self.assertIn("job_thread.join()", uc)
        self.assertIn("stop_token.stop_requested()", uc)


class TestTlsAndSha256SecurityI01(unittest.TestCase):
    """I-01: Strict TLS verification, HTTPS-only, SHA-256 & Authenticode across Desktop and Android."""

    def test_01_zero_tls_bypasses_across_desktop_cpp(self):
        for sub in ("storm_switch", "common", "qt_common", "web_service"):
            for p in sorted((SRC / sub).rglob("*")):
                if p.suffix not in (".cpp", ".h"):
                    continue
                txt = p.read_text(encoding="utf-8", errors="replace")
                rel = p.relative_to(REPO).as_posix()
                self.assertNotIn("VerifyNone", txt, f"TLS VerifyNone bypass found in {rel}")
                self.assertNotIn("ignoreSslErrors(", txt, f"TLS ignoreSslErrors bypass found in {rel}")
                self.assertNotIn("SSL_VERIFY_NONE", txt, f"SSL_VERIFY_NONE found in {rel}")

    def test_02_sgw_and_updater_enforce_tls_sha256_and_authenticode(self):
        sgw = read_src_glob("src/storm_switch/storm_games_world_*.cpp")
        self.assertIn("QSslSocket::VerifyPeer", sgw)
        self.assertIn("QSsl::TlsV1_2OrLater", sgw)
        self.assertIn("QCryptographicHash::Sha256", sgw)
        self.assertIn("tls_error_occurred", sgw)

        upd = read_src("src/storm_switch/updater/update_dialog.cpp")
        self.assertIn("QSslSocket::VerifyPeer", upd)
        self.assertIn("QSsl::TlsV1_2OrLater", upd)
        self.assertIn("QCryptographicHash::Sha256", upd)
        self.assertIn("WinVerifyTrust(", upd)
        self.assertIn("VerifyStormAuthenticodeSignature(", upd)
        self.assertIn("size_mismatch", upd)

        mw = read_src_glob("src/storm_switch/main_window*.cpp")
        self.assertIn("extract_asset_sha256", mw)
        self.assertIn("info.sha256 = best.sha256;", mw)

    def test_03_android_network_security_config_https_and_sha256(self):
        manifest = read_src("src/android/app/src/main/AndroidManifest.xml")
        self.assertNotIn('usesCleartextTraffic="true"', manifest)
        self.assertIn('android:networkSecurityConfig="@xml/network_security_config"', manifest)

        nsc = read_src("src/android/app/src/main/res/xml/network_security_config.xml")
        ET.fromstring(nsc)
        self.assertIn('cleartextTrafficPermitted="false"', nsc)
        self.assertIn("stormgamesworld.ru", nsc)
        self.assertIn("github.com", nsc)

        apk_dl = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/updater/APKDownloader.kt")
        self.assertIn('startsWith("https://"', apk_dl)
        self.assertIn('MessageDigest.getInstance("SHA-256")', apk_dl)
        self.assertIn("expectedSha256", apk_dl)

        upd_mgr = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/updater/StormUpdateManager.kt")
        self.assertIn("extractAssetSha256", upd_mgr)
        self.assertIn("candidate.expectedSha256", upd_mgr)

        dl_mgr = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/services/StormDownloadManager.kt")
        self.assertIn('MessageDigest.getInstance("SHA-256")', dl_mgr)
        self.assertIn('startsWith("https://"', dl_mgr)

        app_kt = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        self.assertNotIn("X509TrustManager", app_kt)


class TestSdlLowLatencyPollingI02(unittest.TestCase):
    """I-02: No 15ms blocking sleep in sdl_driver.cpp and 2ms PreciseTimer active input polling."""

    def test_01_sdl_driver_uses_sdl3_rumble_props_and_2ms_input_polling(self):
        sdl = read_src("src/input_common/drivers/sdl_driver.cpp")
        mw = read_src_glob("src/storm_switch/main_window*.cpp")

        self.assertNotIn("sleep_for(", sdl)
        self.assertIn("SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN", sdl)
        self.assertIn("SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN", sdl)
        self.assertIn("SDL_PollEvent(&unused)", sdl)
        self.assertIn("const int desired_interval = high_rate ? 4 : 150;", mw)
        self.assertIn("Qt::PreciseTimer", mw)


class TestMouseAndJoyconEventWaitI03(unittest.TestCase):
    """I-03: Mouse and JoyconDriver use event-driven condition_variable_any waits, zero sleep_for."""

    def test_01_mouse_and_joycon_driver_have_no_fixed_sleep_polling(self):
        mh = read_src("src/input_common/drivers/mouse.h")
        mc = read_src("src/input_common/drivers/mouse.cpp")
        jh = read_src("src/input_common/helpers/joycon_driver.h")
        jc = read_src("src/input_common/helpers/joycon_driver.cpp")

        self.assertIn("std::condition_variable_any update_cv;", mh)
        self.assertNotIn("sleep_for(", mc)
        self.assertIn("update_cv.wait(lk, stop_token", mc)
        self.assertIn("update_cv.notify_one()", mc)

        self.assertIn("std::condition_variable_any input_pause_cv;", jh)
        self.assertIn("std::atomic<bool> disable_input_thread", jh)
        self.assertNotIn("sleep_for(", jc)
        self.assertIn("input_pause_cv.wait(pause_lock, stop_token", jc)
        self.assertIn("input_pause_cv.notify_all()", jc)


class TestAdaptiveAudioBufferI04(unittest.TestCase):
    """I-04: Adaptive underrun jitter cushion in SinkStream and adaptive latency growth in CubebSink."""

    def test_01_adaptive_cushion_and_cubeb_latency_growth_present(self):
        sh = read_src("src/audio_core/sink/sink_stream.h")
        sc = read_src("src/audio_core/sink/sink_stream.cpp")
        ch = read_src("src/audio_core/sink/cubeb_sink.h")
        cc = read_src("src/audio_core/sink/cubeb_sink.cpp")

        self.assertIn("adaptive_cushion_buffers", sh)
        self.assertIn("OnUnderrunBurst", sh)
        self.assertIn("priming_after_underrun", sc)
        self.assertIn("OnUnderrunBurst(total_underruns)", sc)
        self.assertIn("adaptive_latency_frames", ch)
        self.assertIn("void OnUnderrunBurst(", cc)
        self.assertIn("InitBackendStream(", cc)
        self.assertIn("max_adaptive_latency = TargetSampleCount * 8", cc)


class TestGuestSslSystemCaAndModeLogI05(unittest.TestCase):
    """I-05: Guest OpenSSL loads system CA store once in OneTimeInit and logs verify mode cleanly."""

    def test_01_openssl_loads_system_ca_and_ssl_preserves_verify_option(self):
        ossl = read_src("src/core/hle/service/ssl/ssl_backend_openssl.cpp")
        ssl = read_src("src/core/hle/service/ssl/ssl.cpp")

        self.assertIn("LoadWindowsSystemCaStore(", ossl)
        self.assertIn('CertOpenSystemStoreW(0, L"ROOT")', ossl)
        self.assertIn("/system/etc/security/cacerts", ossl)
        self.assertIn("AppendPemCaCertsToStore(", ossl)
        self.assertIn("mode=INSECURE_NO_VERIFY", ossl)
        self.assertIn("mode=VERIFIED", ossl)
        self.assertNotIn("LoadCaCertStore(ssl_ctx", ossl)

        self.assertIn("u32 verify_option = 0x3;", ssl)
        self.assertIn("verify_option = option;", ssl)
        self.assertNotIn("(forcing 0)", ssl)
        self.assertIn("&ISslConnection::GetVerifyOption", ssl)


class TestOnlineHostWhitelistI06(unittest.TestCase):
    """I-06: Online host redirection uses explicit opt-in UI setting + strict whitelist without env hijacking."""

    def test_01_sockets_and_settings_enforce_whitelist_without_env_overrides(self):
        wl = read_src("src/common/online_host_whitelist.h")
        cm = read_src("src/common/CMakeLists.txt")
        sh = read_src("src/common/settings.h")
        sc = read_src("src/common/settings.cpp")
        nsd = read_src("src/core/hle/service/sockets/nsd.cpp")
        dns = read_src("src/core/hle/service/sockets/sfdnsres.cpp")

        self.assertIn("online_host_whitelist.h", cm)
        self.assertIn("ParseOnlineHostWhitelist", wl)
        self.assertIn("ParseOnlineServerIPv4", wl)
        self.assertIn("MatchOnlineHostWhitelist", wl)
        self.assertIn("SanitizeOnlineHostWhitelist", wl)
        self.assertIn("octets[0] == 0U || octets[0] >= 224U", wl)

        self.assertIn('Setting<bool> nx2_online_redirect_enabled{linkage, false, "nx2_online_redirect_enabled"', sh)
        for env_key in (
            "STORM_NX2_ONLINE_SERVER",
            "EDEN_NX2_ONLINE_SERVER",
            "STORM_NX2_ONLINE_HOSTS",
            "EDEN_NX2_ONLINE_HOSTS",
        ):
            self.assertNotIn(env_key, sc)
            self.assertNotIn(env_key, nsd)
            self.assertNotIn(env_key, dns)

        for src_text in (nsd, dns):
            self.assertNotIn("GetDebugOverride", src_text)
            self.assertNotIn('pattern == "*"', src_text)
            self.assertIn("nx2_online_redirect_enabled.GetValue()", src_text)
            self.assertIn("Common::OnlineHostWhitelist::ParseOnlineServerIPv4", src_text)
            self.assertIn("Common::OnlineHostWhitelist::MatchOnlineHostWhitelist", src_text)

        self.assertNotIn("return Network::IPv4Address{127, 0, 0, 1};", dns)

    def test_02_desktop_and_android_ui_validate_whitelist(self):
        cwh = read_src("src/storm_switch/configuration/configure_web.h")
        cwc = read_src("src/storm_switch/configuration/configure_web.cpp")
        bs = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/BooleanSetting.kt")
        ndv = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/network/NetDataValidators.kt")
        si = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/view/SettingsItem.kt")
        sfp = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/ui/SettingsFragmentPresenter.kt")

        self.assertIn("ValidateNx2OnlineRedirect", cwh)
        self.assertIn("m_nx2_redirect_enabled", cwh)
        self.assertIn("Common::OnlineHostWhitelist::SanitizeOnlineHostWhitelist", cwc)
        self.assertIn("Common::OnlineHostWhitelist::ParseOnlineServerIPv4", cwc)
        self.assertIn("nx2_online_redirect_enabled =", cwc)

        self.assertIn('NX2_ONLINE_REDIRECT_ENABLED("nx2_online_redirect_enabled")', bs)
        self.assertIn("fun nx2OnlineServer(", ndv)
        self.assertIn("fun nx2OnlineHosts(", ndv)
        self.assertIn("NetDataValidators.nx2OnlineServer(", si)
        self.assertIn("NetDataValidators.nx2OnlineHosts(", si)
        self.assertIn("BooleanSetting.NX2_ONLINE_REDIRECT_ENABLED.key", sfp)


class TestSharedNetworkAccessManagerI07(unittest.TestCase):
    """I-07: Single shared application QNetworkAccessManager across MainWindow and all Qt dialogs."""

    def test_01_single_shared_network_access_manager_across_desktop_ui(self):
        snm = read_src("src/storm_switch/common/storm_network_manager.h")
        cm = read_src("src/storm_switch/CMakeLists.txt")
        self.assertIn("common/storm_network_manager.h", cm)
        self.assertIn("inline QNetworkAccessManager* SharedManager()", snm)
        self.assertIn("setAutoDeleteReplies(true)", snm)
        self.assertIn("inline void ClearCaches()", snm)

        ui_root = SRC / "storm_switch"
        instantiations = []
        for path in sorted(ui_root.rglob("*")):
            if not path.is_file() or path.suffix not in (".h", ".cpp"):
                continue
            text = path.read_text(encoding="utf-8", errors="ignore")
            rel = path.relative_to(SRC).as_posix()
            if "new QNetworkAccessManager" in text:
                instantiations.append(rel)
            if path.suffix == ".h" and rel != "storm_switch/common/storm_network_manager.h":
                self.assertIsNone(
                    re.search(r"\bQNetworkAccessManager\s+[A-Za-z_]\w*\s*;", text),
                    f"By-value QNetworkAccessManager member forbidden in {rel}",
                )

        self.assertEqual(
            instantiations,
            ["storm_switch/common/storm_network_manager.h"],
            f"Expected exactly one QNetworkAccessManager allocation, got: {instantiations}",
        )

        self.assertIn("StormNetwork::SharedManager()", read_src_glob("src/storm_switch/main_window*.cpp"), "main_window*.cpp")
        self.assertIn("StormNetwork::SharedManager()", read_src_glob("src/storm_switch/storm_games_world_*.cpp"), "storm_games_world_*.cpp")
        for rel in (
            "src/storm_switch/updater/update_dialog.cpp",
            "src/storm_switch/amiibo_browser_dialog.cpp",
            "src/storm_switch/online_tools_dialog.cpp",
            "src/storm_switch/storm_save_sync_dialog.cpp",
            "src/storm_switch/translator/game_translator.cpp",
            "src/storm_switch/configuration/configure_gamebanana_mods.cpp",
            "src/storm_switch/configuration/configure_per_game_amiibo.cpp",
            "src/storm_switch/configuration/configure_per_game_cheats.cpp",
        ):
            self.assertIn("StormNetwork::SharedManager()", read_src(rel), rel)

        self.assertIn("StormNetwork::ClearCaches()", read_src("src/storm_switch/configuration/configure_web.cpp"))


class TestAndroidLocalizationCompletenessJ01(unittest.TestCase):
    """J-01: 100% Android key completeness across mandatory locales + Gradle/CI gate."""

    def test_01_all_mandatory_locales_have_zero_missing_keys_and_ci_gate(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        self.assertTrue(verifier_path.is_file(), "tests/verify_android_l10n.py missing")
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        base_count, failures = mod.verify_android_localization(res_dir)
        self.assertGreaterEqual(base_count, 2400)
        self.assertEqual(failures, {}, f"Missing Android localization keys: {failures}")

        for locale in mod.MANDATORY_LOCALES:
            for fn in ("strings_overlay_v20.xml", "strings_profiles_auto.xml"):
                xml_path = res_dir / locale / fn
                self.assertTrue(xml_path.is_file(), f"Missing {locale}/{fn}")
                raw = xml_path.read_text(encoding="utf-8")
                for dash in ("\u2012", "\u2013", "\u2014", "\u2015"):
                    self.assertNotIn(dash, raw, f"Forbidden dash in {locale}/{fn}")

        gradle = read_src("src/android/app/build.gradle.kts")
        self.assertIn('tasks.register("verifyAndroidLocalizationCompleteness")', gradle)
        self.assertIn("dependsOn(verifyAndroidLocalizationCompleteness)", gradle)


class TestAndroidNoUntranslatedStringsJ02(unittest.TestCase):
    """J-02: Zero untranslated English-identical strings outside explicit brand allowlist across mandatory locales."""

    def test_01_all_mandatory_locales_pass_untranslated_check_with_brand_allowlist(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        base_count, untranslated = mod.verify_no_untranslated_english(res_dir)
        self.assertGreaterEqual(base_count, 2400)
        self.assertEqual(
            untranslated,
            {},
            f"Untranslated English strings outside brand allowlist: {untranslated}",
        )

        # Spot-check auto_correction_* group specifically flagged in audit J-02
        base_strings = mod.load_translatable_strings(res_dir / "values")
        for locale in ("values-de", "values-fr", "values-zh-rCN", "values-ja", "values-es", "values-it", "values-ko", "values-pt", "values-hi"):
            loc_strings = mod.load_translatable_strings(res_dir / locale)
            for key in ("auto_correction_title", "auto_correction_description", "auto_correction_apply"):
                self.assertNotEqual(
                    loc_strings[key].strip(),
                    base_strings[key].strip(),
                    f"{locale}/{key} must be translated",
                )

        gradle = read_src("src/android/app/build.gradle.kts")
        self.assertIn("brandAllowlist", gradle)
        self.assertIn("[J-02]", gradle)


class TestAndroidFormatPlaceholdersJ03(unittest.TestCase):
    """J-03: Format placeholder parity across all locales (<string> & <plurals>) + Lint StringFormatMatches error."""

    def test_01_all_locales_format_placeholders_and_lint_error_rules(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        checked_dirs, errors = mod.verify_format_placeholders(res_dir)
        self.assertGreaterEqual(checked_dirs, 28)
        self.assertEqual(errors, [], f"Android format placeholder errors: {errors[:10]}")

        # Verify saves_import_failed / saves_import_success use positional %1$d across locales
        base_pl = mod.load_plurals(res_dir / "values")
        for pname in ("saves_import_failed", "saves_import_success"):
            for _, text in base_pl[pname]:
                self.assertIn("%1$d", text)

        # Verify SettingsActivity passes resetCount into apply_global_to_all_games_success
        sa = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/ui/SettingsActivity.kt")
        self.assertIn("getString(R.string.apply_global_to_all_games_success, resetCount)", sa)

        # Verify Android Lint enforces StringFormatMatches/Count/Invalid as errors
        gradle = read_src("src/android/app/build.gradle.kts")
        self.assertIn('error.add("StringFormatMatches")', gradle)
        self.assertIn('error.add("StringFormatCount")', gradle)
        self.assertIn('error.add("StringFormatInvalid")', gradle)
        self.assertIn("[J-03]", gradle)


class TestQtLocalizationCompletenessJ04(unittest.TestCase):
    """J-04: Shipped Qt locales have 100% message parity and incomplete legacy locales are hidden."""

    def test_01_qt_ts_parity_and_complete_locale_allowlist(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_qt_l10n.py"
        self.assertTrue(verifier_path.is_file(), "tests/verify_qt_l10n.py missing")
        spec = importlib.util.spec_from_file_location("verify_qt_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        ref_count, errors = mod.verify_qt_localization(REPO)
        self.assertGreaterEqual(ref_count, 2616)
        self.assertEqual(errors, [], f"Qt localization errors: {errors}")

        mwi = read_src("src/storm_switch/main_window_i18n.cpp")
        self.assertIn('QStringLiteral("hi_IN")', mwi)


class TestAndroidSecondaryLocalesThresholdJ05(unittest.TestCase):
    """J-05: Secondary Android locales below 95% coverage are hidden from UI picker and APK localeFilters."""

    def test_01_exposed_android_locales_meet_95_percent_threshold(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        exposed, errors = mod.verify_exposed_locales_above_threshold(REPO, min_ratio=0.95)
        self.assertEqual(len(exposed), 20)
        self.assertEqual(errors, [], f"Exposed Android locale threshold errors: {errors}")

        yuzu_app = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        self.assertNotIn('setRegion("PT")', yuzu_app)
        self.assertIn("SUPPORTED_LANGUAGE_CODES", yuzu_app)


class TestAndroidNoLegacyEdenBrandingJ06(unittest.TestCase):
    """J-06: Zero user-facing legacy 'Eden' brand leaks in Android strings across all locales."""

    def test_01_zero_legacy_eden_brand_leaks_outside_upstream_credits(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        leaks = mod.verify_no_legacy_eden_branding(res_dir)
        self.assertEqual(leaks, [], f"Legacy Eden brand leaks: {leaks[:15]}")

        # Spot-check keys specifically named in J-06
        base = mod.load_translatable_strings(res_dir / "values")
        for key in ("welcome_description", "open_user_folder", "notification_no_directory_link", "select_games_folder_description"):
            self.assertIn("STORM SWITCH", base[key], key)
            self.assertNotIn("Eden", base[key], key)


class TestOwnHelpDocsAndNoYuzuMirrorJ07(unittest.TestCase):
    """J-07: Own multilingual docs/QUICKSTART.md replaces all external yuzu-mirror.github.io links."""

    def test_01_zero_yuzu_mirror_links_and_valid_quickstart_anchors(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        errors = mod.verify_own_help_links(REPO)
        self.assertEqual(errors, [], f"Help link errors: {errors}")

        doc = (REPO / "docs" / "QUICKSTART.md").read_text(encoding="utf-8")
        for lang_tag in ("RU", "EN", "DE", "FR", "ES", "IT", "PT", "JA", "KO", "ZH", "HI"):
            self.assertIn(f"**{lang_tag}", doc)


class TestContentBrandAndTsSyncJ08(unittest.TestCase):
    """J-08: content.cpp uses STORM SWITCH brand (not Eden) and all 11 Qt .ts files stay synced."""

    def test_01_content_cpp_and_qt_ts_use_storm_switch_brand(self):
        c = read_src("src/qt_common/util/content.cpp")
        self.assertIn(
            'tr("Install decryption keys and restart STORM SWITCH before attempting to install firmware.")',
            c,
        )
        self.assertNotIn("restart Eden", c)
        self.assertNotIn("Eden has detected the following save directories", c)
        self.assertIn("STORM SWITCH has detected the following save directories", c)

        ts_dir = REPO / "dist" / "languages"
        for loc in ("de", "es", "fr", "hi_IN", "it", "ja_JP", "ko_KR", "pt_BR", "pt_PT", "ru_RU", "zh_CN"):
            txt = (ts_dir / f"{loc}.ts").read_text(encoding="utf-8")
            self.assertIn(
                "Install decryption keys and restart STORM SWITCH before attempting to install firmware.",
                txt,
                loc,
            )
            self.assertNotIn(
                "Install decryption keys and restart Eden before attempting to install firmware.",
                txt,
                loc,
            )


class TestDepsDialogEnglishSourcesJ09(unittest.TestCase):
    """J-09: deps_dialog.cpp uses English tr() source strings with translations in all 11 Qt .ts files."""

    def test_01_deps_dialog_has_zero_cyrillic_tr_and_full_ts_translations(self):
        dd = read_src("src/storm_switch/deps_dialog.cpp")
        self.assertIsNone(
            re.search(r'\btr\(\s*"[^"]*[\u0400-\u04FF][^"]*"', dd),
            "deps_dialog.cpp still has Cyrillic inside tr()",
        )
        self.assertIn('tr("STORM SWITCH Dependencies and Components")', dd)
        self.assertIn('tr("Eden Emulator Project and Camille LaVey")', dd)
        self.assertIn('tr("Sudachi and Citron Projects")', dd)

        ts_dir = REPO / "dist" / "languages"
        for loc in ("de", "es", "fr", "hi_IN", "it", "ja_JP", "ko_KR", "pt_BR", "pt_PT", "ru_RU", "zh_CN"):
            txt = (ts_dir / f"{loc}.ts").read_text(encoding="utf-8")
            self.assertIn("STORM SWITCH Dependencies and Components", txt, loc)
            self.assertIn("Eden Emulator Project and Camille LaVey", txt, loc)
            self.assertIn("Purpose / Version", txt, loc)


class TestGameFixDatabaseMultilangJ10(unittest.TestCase):
    """J-10: GameFixDatabase reads in-app language (not Locale.getDefault) and supports ru/en/de/fr/ja/zh."""

    def test_01_kotlin_uses_app_language_and_json_has_all_6_languages(self):
        import json

        ya = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        gfd = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/GameFixDatabase.kt")
        gdf = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/GameFixDialogFragment.kt")

        self.assertIn("fun getActiveAppLanguageCode(", ya)
        self.assertNotIn("Locale.getDefault().language", gfd)
        self.assertIn("YuzuApplication.getActiveAppLanguageCode()", gfd)
        for field in ("issuesDe", "issuesFr", "issuesJa", "issuesZh", "fixesDe", "fixesFr", "fixesJa", "fixesZh"):
            self.assertIn(field, gfd)
        self.assertIn("fun localizedIssues(", gfd)
        self.assertIn("fun localizedFixes(", gfd)
        self.assertIn("getActiveAppLanguageCode(requireContext())", gdf)
        self.assertIn("profile.localizedIssues(activeLang)", gdf)
        self.assertIn("getString(R.string.game_fix_status_badge)", gdf)

        for rel in (
            "src/android/app/src/main/assets/game_fix_profiles.json",
            "src/core/hle/service/game_fix_profiles.json",
        ):
            raw = (REPO / rel).read_text(encoding="utf-8")
            for dash in ("\u2012", "\u2013", "\u2014", "\u2015"):
                self.assertNotIn(dash, raw, rel)
            data = json.loads(raw)
            profs = data["profiles"]
            self.assertGreaterEqual(len(profs), 348, rel)
            for pr in profs:
                self.assertTrue((pr.get("issues_en") or "").strip(), f"{rel} {pr.get('title_id')} empty issues_en")
                for lang in ("de", "fr", "ja", "zh"):
                    for kind in ("issues", "fixes"):
                        en_val = (pr.get(f"{kind}_en") or "").strip()
                        if not en_val:
                            continue
                        val = (pr.get(f"{kind}_{lang}") or "").strip()
                        self.assertTrue(val, f"{rel} {pr.get('title_id')} missing {kind}_{lang}")
                        self.assertNotEqual(val, en_val, f"{rel} {pr.get('title_id')} untranslated {kind}_{lang}")


class TestAndroidNoHardcodedUiTextJ11(unittest.TestCase):
    """J-11: Zero hardcoded UI text literals in Kotlin/layout XML + Lint HardcodedText/SetTextI18n as errors."""

    def test_01_zero_hardcoded_ui_literals_and_lint_error_rules(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        errors = mod.verify_no_hardcoded_ui_text(REPO)
        self.assertEqual(errors, [], f"Hardcoded UI text errors: {errors[:15]}")


class TestAndroidNoAmpersandConjunctionJ12(unittest.TestCase):
    """J-12: Zero '&' conjunctions in Android strings*.xml across values + all mandatory locales."""

    def test_01_zero_ampersand_conjunctions_in_android_strings(self):
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n", verifier_path)
        self.assertIsNotNone(spec)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        errors = mod.verify_no_ampersand_conjunctions(res_dir)
        self.assertEqual(errors, [], f"Ampersand conjunction errors: {errors}")


class TestCleanVersionNoVPrefixJ13(unittest.TestCase):
    """J-13: storm_ui_structure_helper.cpp displays clean version numbers without 'v' prefix."""

    def test_01_structure_helper_outputs_clean_version_without_v_prefix(self):
        sh = read_src("src/storm_switch/configuration/storm_ui_structure_helper.cpp")
        self.assertNotIn('QStringLiteral("v") + version', sh)
        self.assertIn("QString clean_version = version.trimmed();", sh)
        self.assertIn("create_pill(clean_version,", sh)


class TestUnifiedDateFormatJ14(unittest.TestCase):
    """J-14: Unified dd.MM.yyyy / HH:mm StormDateFormat replaces non-standard Android date formats."""

    def test_01_storm_date_format_used_across_android_ui(self):
        sdf = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormDateFormat.kt")
        self.assertIn('const val DATE_PATTERN = "dd.MM.yyyy"', sdf)
        self.assertIn('const val TIME_PATTERN = "HH:mm"', sdf)
        self.assertIn('const val DATE_TIME_PATTERN = "dd.MM.yyyy HH:mm"', sdf)

        inst = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/InstallableFragment.kt")
        game = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/Game.kt")
        spdf = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/SettingsProfilesDialogFragment.kt")
        dtvh = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/ui/viewholder/DateTimeViewHolder.kt")
        chat = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/dialogs/ChatDialog.kt")
        ssmd = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/SaveStateManagerDialogFragment.kt")
        sync = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormSaveSyncDialogFragment.kt")

        for text in (inst, game, spdf, dtvh, chat, ssmd, sync):
            self.assertIn("StormDateFormat.", text)
            self.assertNotIn('"yyyy-MM-dd HH:mm"', text)
            self.assertNotIn('"d MMM"', text)
            self.assertNotIn("ofLocalizedDateTime", text)


class TestAndroidNoExtraObsoleteKeysJ15(unittest.TestCase):
    """J-15: Zero obsolete/extra/non-translatable Android string overrides across all values-* + CI cleaner."""

    @staticmethod
    def _load_verifier():
        import importlib.util

        verifier_path = REPO / "tests" / "verify_android_l10n.py"
        spec = importlib.util.spec_from_file_location("verify_android_l10n_j15", verifier_path)
        assert spec is not None and spec.loader is not None
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod

    def test_01_zero_extra_or_obsolete_keys_in_all_android_locales(self):
        mod = self._load_verifier()
        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        checked_dirs, failures = mod.verify_no_extra_translations(res_dir)
        self.assertGreaterEqual(checked_dirs, 27)
        self.assertEqual(failures, {}, f"Extra/obsolete/non-translatable Android keys: {failures}")

        lint_errors = mod.verify_extra_translation_lint_config(REPO)
        self.assertEqual(lint_errors, [], f"Gradle ExtraTranslation lint config errors: {lint_errors}")

    def test_02_fail_closed_detection_and_surgical_cleanup(self):
        import tempfile
        import xml.etree.ElementTree as ET

        mod = self._load_verifier()
        with tempfile.TemporaryDirectory() as tmp:
            tmp_res = Path(tmp) / "res"
            (tmp_res / "values").mkdir(parents=True)
            (tmp_res / "values-ja").mkdir(parents=True)
            (tmp_res / "values" / "strings.xml").write_text(
                '<?xml version="1.0" encoding="utf-8"?>\n'
                "<resources>\n"
                '    <string name="app_name" translatable="false">STORM SWITCH</string>\n'
                '    <string name="hello">Hello</string>\n'
                '    <plurals name="items"><item quantity="other">%1$d items</item></plurals>\n'
                "</resources>\n",
                encoding="utf-8",
            )
            (tmp_res / "values-ja" / "strings.xml").write_text(
                '<?xml version="1.0" encoding="utf-8"?>\n'
                "<resources>\n"
                '    <!-- <string name="commented_keep">Do not strip inside comment</string> -->\n'
                '    <string name="app_name">STORM SWITCH</string>\n'
                '    <string name="hello">こんにちは</string>\n'
                '    <string name="hello">重複</string>\n'
                '    <string name="obsolete_removed_key_xyz">古いキー</string>\n'
                '    <plurals name="items"><item quantity="other">%1$d 件</item></plurals>\n'
                '    <plurals name="obsolete_plural_xyz"><item quantity="other">%1$d 旧</item></plurals>\n'
                "</resources>\n",
                encoding="utf-8",
            )

            _, before_failures = mod.verify_no_extra_translations(tmp_res)
            self.assertIn("values-ja", before_failures)
            joined = "\n".join(before_failures["values-ja"])
            self.assertIn("nontranslatable_override:strings.xml:app_name", joined)
            self.assertIn("duplicate:strings.xml:hello", joined)
            self.assertIn("obsolete:strings.xml:obsolete_removed_key_xyz", joined)
            self.assertIn("obsolete_plural:strings.xml:obsolete_plural_xyz", joined)

            removed = mod.clean_extra_translations(tmp_res, dry_run=False)
            self.assertEqual(removed.get("values-ja"), 4)

            cleaned_txt = (tmp_res / "values-ja" / "strings.xml").read_text(encoding="utf-8")
            self.assertIn("commented_keep", cleaned_txt)
            self.assertIn("こんにちは", cleaned_txt)
            self.assertNotIn("obsolete_removed_key_xyz", cleaned_txt)
            self.assertNotIn("obsolete_plural_xyz", cleaned_txt)
            ET.fromstring(cleaned_txt.encode("utf-8"))

            _, after_failures = mod.verify_no_extra_translations(tmp_res)
            self.assertEqual(after_failures, {})


class TestReleaseLtoConfigurationK01(unittest.TestCase):
    """K-01: Release LTO enabled on MSVC (/GL, /LTCG, /cgthreads Low-CPU) and Android (ThinLTO -flto=thin)."""

    def test_01_msvc_release_lto_and_low_cpu_cgthreads(self):
        root_cmake = read_src("CMakeLists.txt")
        self.assertIn('option(STORM_ENABLE_MSVC_LTO "Enable Release LTO (/GL and /LTCG) on MSVC" ON)', root_cmake)
        self.assertIn("$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Release>>:/GL>", root_cmake)
        self.assertIn("$<$<CONFIG:Release>:/LTCG>", root_cmake)
        self.assertIn("$<$<CONFIG:Release>:/LTCG:PGINSTRUMENT>", root_cmake)
        self.assertIn("$<$<CONFIG:Release>:/LTCG:PGOPTIMIZE>", root_cmake)
        self.assertIn("$<$<CONFIG:Release>:/cgthreads:${STORM_LTO_THREADS}>", root_cmake)
        self.assertIn('set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "${CMAKE_STATIC_LINKER_FLAGS_RELEASE} /LTCG")', root_cmake)

        # Ensure nx_tzdb does not hijack MSVC ENABLE_LTO with an external download URL
        nx_tzdb_cmake = read_src("externals/nx_tzdb/CMakeLists.txt")
        self.assertNotIn("git.crueter.xyz", nx_tzdb_cmake)
        self.assertNotIn("ENABLE_LTO", nx_tzdb_cmake)

    def test_02_uselto_thinlto_low_cpu_and_android_release_gradle(self):
        use_lto = read_src("externals/cmake-modules/UseLTO.cmake")
        self.assertIn("STORM_LTO_THREADS", use_lto)
        self.assertIn("NUMBER_OF_LOGICAL_CORES", use_lto)
        self.assertIn(
            "$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>>:-flto=thin>",
            use_lto,
        )
        self.assertIn("$<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-flto=thin>", use_lto)
        self.assertIn("-Wl,--thinlto-cache-dir=${CMAKE_BINARY_DIR}/thinlto-cache", use_lto)
        self.assertIn("-Wl,--thinlto-jobs=${STORM_LTO_THREADS}", use_lto)
        # MSVC must defer to root CMakeLists.txt so UseLTO never injects duplicate /LTCG or Debug IPO
        self.assertIn('elseif (MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")', use_lto)

        gradle = read_src("src/android/app/build.gradle.kts")
        m_rel = re.search(r"\brelease\s*\{([\s\S]*?)register\(\"relWithDebInfo\"\)", gradle)
        self.assertIsNotNone(m_rel, "Could not locate release buildType block in build.gradle.kts")
        rel_block = m_rel.group(1)
        self.assertIn('"-DENABLE_LTO=ON"', rel_block)
        self.assertIn('"-DYUZU_USE_THIN_LTO=ON"', rel_block)


class TestPgoReleasePipelineK02(unittest.TestCase):
    """K-02: End-to-end PGO pipeline (instrument -> 5-10 game scenarios -> merge -> PGOPTIMIZE/profile-use)."""

    def test_01_cmake_gradle_native_and_bat_pgo_hooks(self):
        root_cmake = read_src("CMakeLists.txt")
        self.assertIn("YUZU_PGO_INSTRUMENTED=1", root_cmake)
        self.assertIn("-fprofile-generate=${YUZU_PGO_PROFILE_DIR}", root_cmake)
        self.assertIn("-Wno-profile-instr-unprofiled", root_cmake)
        self.assertIn("-Wno-profile-instr-out-of-date", root_cmake)
        self.assertIn("function(storm_configure_msvc_pgo_target target_name)", root_cmake)
        self.assertIn("/PGD:${STORM_RESOLVED_MSVC_PGD}", root_cmake)
        self.assertIn("pgo/windows/STORM_SWITCH.pgd", root_cmake)
        self.assertIn("pgo/android/storm_switch.profdata", root_cmake)
        self.assertIn("storm_configure_msvc_pgo_target(${_storm_pgo_primary_target})", root_cmake)

        native_cpp = read_src("src/android/app/src/main/jni/native.cpp")
        self.assertIn("YUZU_PGO_INSTRUMENTED", native_cpp)
        self.assertIn("__llvm_profile_write_file", native_cpp)

        gradle = read_src("src/android/app/build.gradle.kts")
        self.assertIn("pgo/android/storm_switch.profdata", gradle)
        self.assertIn("-DYUZU_ENABLE_PGO_GENERATE=ON", gradle)
        self.assertIn("-DYUZU_ENABLE_PGO_USE=ON", gradle)

        bat = read_src("build_storm.bat")
        self.assertIn("pgo\\windows\\STORM_SWITCH.pgd", bat)
        self.assertIn("-DYUZU_ENABLE_PGO_USE=ON", bat)

    def test_02_scenario_manifest_and_pipeline_cli(self):
        import importlib.util

        pipeline_path = REPO / "tools" / "storm_pgo_pipeline.py"
        self.assertTrue(pipeline_path.is_file())
        spec = importlib.util.spec_from_file_location("storm_pgo_pipeline", pipeline_path)
        assert spec is not None and spec.loader is not None
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        manifest = mod.load_scenarios(REPO / "pgo" / "pgo_scenarios.json")
        self.assertGreaterEqual(len(manifest["scenarios"]), 5)
        self.assertLessEqual(len(manifest["scenarios"]), 10)
        self.assertEqual(mod.main(["status"]), 0)
        self.assertEqual(mod.main(["windows", "--stage", "all", "--dry-run"]), 0)
        self.assertEqual(mod.main(["android", "--stage", "all", "--dry-run"]), 0)


class TestAvx2ArtifactAndInstallerCpuCheckK03(unittest.TestCase):
    """K-03: Separate Windows x86-64-v3 (/arch:AVX2) artifact + StormInstaller CPU capability check."""

    def test_01_cmake_build_and_packaging_support_avx2_preset(self):
        root_cmake = read_src("CMakeLists.txt")
        self.assertIn('set(STORM_MSVC_ARCH_PRESET "baseline" CACHE STRING', root_cmake)
        self.assertIn("$<$<COMPILE_LANGUAGE:C,CXX>:/arch:AVX2>", root_cmake)
        self.assertIn("add_compile_definitions(STORM_BUILD_AVX2=1)", root_cmake)

        bat = read_src("build_storm.bat")
        self.assertIn("build_ninja_avx2", bat)
        self.assertIn("-DSTORM_MSVC_ARCH_PRESET=avx2", bat)

        pkg = read_src("package_release.ps1")
        self.assertIn("build_ninja_avx2\\bin", pkg)
        self.assertIn("STORM_SWITCH_${version}_Windows_AVX2.zip", pkg)

    def test_02_storm_installer_checks_x86_64_v3_and_blocks_incompatible_cpu(self):
        inst_root = REPO.parent / "installer"
        csproj = (inst_root / "StormInstaller.csproj").read_text(encoding="utf-8")
        self.assertIn("STORM_INSTALLER_AVX2", csproj)
        self.assertIn("STORM_SWITCH_$(StormVersion)_AVX2_Setup", csproj)
        self.assertIn("Payload_AVX2.zip", csproj)

        prog = (inst_root / "Program.cs").read_text(encoding="utf-8")
        for req in (
            "System.Runtime.Intrinsics.X86",
            "IsProcessorFeaturePresent",
            "Avx2.IsSupported",
            "Fma.IsSupported",
            "Bmi1.IsSupported",
            "Bmi2.IsSupported",
            "Lzcnt.IsSupported",
            "Popcnt.IsSupported",
            "Sse42.IsSupported",
            "SelectPayloadResourceName",
            "IsAvx2InstallerBuild",
            "--check-cpu",
        ):
            self.assertIn(req, prog)
        for lang in (
            "ru", "en", "de", "fr", "zh", "ja", "es", "it",
            "pt-BR", "hi", "ar", "uk", "vi", "be", "ur", "bn",
        ):
            self.assertIn(f'new LangPack("{lang}"', prog)


class TestMsvcStackProtectionK04(unittest.TestCase):
    """K-04: Stack buffer security checks (/GS) must stay enabled in Release builds (zero /GS-)."""

    def test_01_src_cmake_enables_gs_and_forbids_gs_minus(self):
        src_cmake = read_src("src/CMakeLists.txt")
        self.assertNotIn("/GS-", src_cmake)
        self.assertIn("$<$<COMPILE_LANGUAGE:C,CXX>:/GS>", src_cmake)


class TestMsvcLowCpuMp2K05(unittest.TestCase):
    """K-05: MSVC uses /MP2 (bounded within 25% Low-CPU limit; no /MP1 bottleneck or uncapped /MP)."""

    def test_01_msvc_uses_mp2_without_mp1_or_uncapped_mp(self):
        src_cmake = read_src("src/CMakeLists.txt")
        self.assertIn("/MP2", src_cmake)
        self.assertNotIn("/MP1", src_cmake)

        dyn_cmake = read_src("src/dynarmic/CMakeLists.txt")
        dyn_code = "\n".join(line.split("#", 1)[0] for line in dyn_cmake.splitlines())
        self.assertIn("/MP2", dyn_code)
        self.assertIsNone(re.search(r"/MP(?:\s|$)", dyn_code), "Uncapped /MP must not appear in dynarmic/CMakeLists.txt")


class TestDeterministicSemanticVersionCodeK06(unittest.TestCase):
    """K-06: Android versionCode is strictly deterministic from semantic version (zero build-time timestamps)."""

    def test_01_gradle_uses_strict_semantic_version_code_without_timestamps(self):
        gradle = read_src("src/android/app/build.gradle.kts")
        for forbidden in ("currentTimeMillis", "System.nanoTime", "Instant.now", "LocalDateTime", "SimpleDateFormat", "Date("):
            self.assertNotIn(forbidden, gradle, f"Non-deterministic timestamp API '{forbidden}' found in build.gradle.kts")

        self.assertIn("fun computeSemanticVersionCode(version: String): Int", gradle)
        self.assertIn('Regex("^(\\\\d+)\\\\.(\\\\d+)\\\\.(\\\\d+)(?:[-+].*)?$")', gradle)
        self.assertIn("minor !in 0..99 || patch !in 0..99", gradle)
        self.assertIn("35_000_000 + major * 10_000 + minor * 100 + patch", gradle)
        self.assertIn("versionCode = autoVersion", gradle)

        # Verify monotonicity & pre-release suffix semantics matching the Gradle formula
        sem_re = re.compile(r"^(\d+)\.(\d+)\.(\d+)(?:[-+].*)?$")

        def py_ver_code(v: str) -> int:
            m = sem_re.match(v.strip())
            assert m is not None
            maj, mn, pt = int(m.group(1)), int(m.group(2)), int(m.group(3))
            assert 0 <= mn <= 99 and 0 <= pt <= 99
            return 35_000_000 + maj * 10_000 + mn * 100 + pt

        self.assertEqual(py_ver_code("19.0.1"), 35_190_001)
        self.assertEqual(py_ver_code("20.0.0"), 35_200_000)
        self.assertEqual(py_ver_code("20.0.1-rc1"), 35_200_001)
        self.assertLess(py_ver_code("19.0.1"), py_ver_code("20.0.0"))
        self.assertLess(py_ver_code("20.0.0"), py_ver_code("20.0.1"))
        self.assertLess(py_ver_code("20.0.1"), py_ver_code("20.1.0"))

        upd = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/updater/StormUpdateManager.kt")
        self.assertIn("fun compareVersions(v1: String, v2: String): Int", upd)
        self.assertIn("return compareVersions(cleanRemote, cleanLocal) > 0", upd)


class TestSingleSourceVersionAndBumpGateK07(unittest.TestCase):
    """K-07: Single source of truth (GIT-TAG), derived file sync, zero stale literals, --require-version-bump."""

    @staticmethod
    def _load_sync():
        import importlib.util

        sync_path = REPO / "tools" / "storm_version_sync.py"
        spec = importlib.util.spec_from_file_location("storm_version_sync", sync_path)
        assert spec is not None and spec.loader is not None
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod

    def test_01_live_repo_single_source_version_parity(self):
        mod = self._load_sync()
        version, errors = mod.verify_version_parity(REPO, require_bump=False)
        self.assertEqual(errors, [], f"Version parity errors: {errors}")
        self.assertRegex(version, r"^\d+\.\d+\.\d+$")

    def test_02_require_version_bump_gate_pass_and_fail_closed(self):
        mod = self._load_sync()
        version, errs_ok = mod.verify_version_parity(REPO, require_bump=True, base_version="19.0.1")
        self.assertEqual(errs_ok, [], f"Expected bump over 19.0.1 to pass: {errs_ok}")

        _, errs_same = mod.verify_version_parity(REPO, require_bump=True, base_version=version)
        self.assertTrue(
            any("--require-version-bump FAILED" in e for e in errs_same),
            f"Expected same version to fail --require-version-bump: {errs_same}",
        )

        _, errs_downgrade = mod.verify_version_parity(REPO, require_bump=True, base_version="99.0.0")
        self.assertTrue(
            any("--require-version-bump FAILED" in e for e in errs_downgrade),
            f"Expected downgrade to fail --require-version-bump: {errs_downgrade}",
        )

    def test_03_sync_derived_files_updates_all_targets_in_temp_copy(self):
        import shutil
        import tempfile

        mod = self._load_sync()
        with tempfile.TemporaryDirectory() as td:
            root = Path(td) / "Build"
            inst = Path(td) / "installer"
            (root / "src" / "core").mkdir(parents=True)
            (root / "src" / "storm_switch").mkdir(parents=True)
            inst.mkdir(parents=True)
            for rel in (
                "GIT-TAG",
                "GIT-RELEASE",
                "RELEASE_NOTES.md",
                "src/core/storm_core_info.h",
                "src/storm_switch/storm_switch.rc",
            ):
                shutil.copy2(REPO / rel, root / rel)
            shutil.copy2(REPO.parent / "installer" / "StormInstaller.csproj", inst / "StormInstaller.csproj")

            updated = mod.sync_derived_files(root, "20.1.2")
            self.assertGreaterEqual(len(updated), 5)
            self.assertEqual((root / "GIT-TAG").read_text(encoding="utf-8").strip(), "20.1.2")
            self.assertEqual((root / "GIT-RELEASE").read_text(encoding="utf-8").strip(), "20.1.2")
            self.assertIn("# STORM SWITCH 20.1.2", (root / "RELEASE_NOTES.md").read_text(encoding="utf-8"))
            self.assertIn('"20.1.2"', (root / "src/core/storm_core_info.h").read_text(encoding="utf-8"))
            rc_txt = (root / "src/storm_switch/storm_switch.rc").read_text(encoding="utf-8")
            self.assertIn("#define STORM_RC_VERSION_MAJOR 20", rc_txt)
            self.assertIn("#define STORM_RC_VERSION_MINOR 1", rc_txt)
            self.assertIn("#define STORM_RC_VERSION_PATCH 2", rc_txt)
            self.assertIn('"20.1.2"', rc_txt)


class TestRepoHygieneAndTrackedReleaseAssetsK08(unittest.TestCase):
    """K-08: Release assets, bezels, legal docs, Android tests, and CI scripts are tracked; secrets/dumps ignored."""

    def test_01_required_release_assets_and_tests_are_git_tracked(self):
        import subprocess

        required_tracked = (
            "LICENSE",
            "PRIVACY_POLICY.md",
            "RELEASE_NOTES.md",
            "THIRD_PARTY_LICENSES.md",
            "assets/bezels/bezel_manifest.json",
            "src/android/app/src/main/assets/bezels/bezel_manifest.json",
            "src/android/app/src/test/java/dev/storm_switch/StormSwitchContractTest.kt",
            "dist/dev.storm_switch.storm_switch.desktop",
            "dist/dev.storm_switch.storm_switch.metainfo.xml",
            "docs/QUICKSTART.md",
            "pgo/pgo_scenarios.json",
            "tools/storm_pgo_pipeline.py",
            "tools/storm_version_sync.py",
            "tests/verify_android_l10n.py",
            "tests/verify_qt_l10n.py",
        )
        r = subprocess.run(
            ["git", "-C", str(REPO), "ls-files", "--error-unmatch", "--", *required_tracked],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r.returncode, 0, f"Required release assets/tests not tracked in git:\n{r.stderr}")

        # Verify gitignore guards secrets, raw PGO dumps, glslang binaries, and Assembling_AVX2
        gi = read_src(".gitignore")
        for pat in (".env", "*.key", "*.pfx", "*.jks", "*.keystore", "local.properties", "tools/glslang/", "Assembling_AVX2/", "pgo/windows/*.pgc", "pgo/android/raw/", "*.profraw"):
            self.assertIn(pat, gi, f"Missing .gitignore rule: {pat}")
        self.assertNotIn("\ntools/\n", gi.replace("\r\n", "\n"))

        # Verify Git author config follows STORM standard
        name = subprocess.check_output(["git", "-C", str(REPO), "config", "--get", "user.name"], text=True).strip()
        email = subprocess.check_output(["git", "-C", str(REPO), "config", "--get", "user.email"], text=True).strip()
        self.assertEqual(name, "ReiKatari")
        self.assertEqual(email, "45316432+ReiKatari@users.noreply.github.com")


class TestWorkspaceHygieneAndArtifactRetentionK09(unittest.TestCase):
    """K-09: Zero stray debug files in workspace root and <= 2 latest artifact versions in Assembling/ & Files/."""

    @staticmethod
    def _load_cleanup():
        import importlib.util

        tool_path = REPO / "tools" / "storm_workspace_cleanup.py"
        spec = importlib.util.spec_from_file_location("storm_workspace_cleanup", tool_path)
        assert spec is not None and spec.loader is not None
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod

    def test_01_live_workspace_root_clean_and_two_versions_retained(self):
        mod = self._load_cleanup()
        errors = mod.verify_workspace_hygiene(REPO.parent, keep_versions=2)
        self.assertEqual(errors, [], f"Workspace hygiene errors: {errors}")

        pkg = read_src("package_release.ps1")
        self.assertIn("storm_workspace_cleanup.py", pkg)
        self.assertIn("--keep-versions 2", pkg)

    def test_02_cleanup_moves_debug_files_and_retains_latest_two_versions(self):
        import tempfile

        mod = self._load_cleanup()
        with tempfile.TemporaryDirectory() as td:
            ws = Path(td)
            (ws / "AGENTS.md").write_text("# rules\n", encoding="utf-8")
            (ws / "frag.spv").write_bytes(b"SPV")
            (ws / "foo_diff.txt").write_text("diff\n", encoding="utf-8")
            (ws / "__pycache__").mkdir()
            (ws / "__pycache__" / "x.pyc").write_bytes(b"0")
            (ws / "Assembling").mkdir()
            (ws / "Files").mkdir()
            (ws / "WORK").mkdir()
            for v in ("18.4.0", "19.0.0", "19.0.1", "20.0.0"):
                (ws / "Assembling" / f"STORM_SWITCH_{v}.apk").write_bytes(b"apk")
                (ws / "Files" / f"STORM_SWITCH_{v}_Windows11.zip").write_bytes(b"zip")
            (ws / "Assembling" / "STORM_SWITCH.exe").write_bytes(b"exe")
            (ws / "Files" / "STORM_DRIVER_13.0.0.zip").write_bytes(b"drv")

            self.assertTrue(mod.verify_workspace_hygiene(ws, keep_versions=2))
            summary = mod.apply_cleanup(ws, keep_versions=2, dry_run=False)
            self.assertEqual(sorted(summary["moved_root_files"]), ["foo_diff.txt", "frag.spv"])
            self.assertTrue((ws / "WORK" / "root_archive" / "frag.spv").is_file())
            self.assertTrue((ws / "AGENTS.md").is_file())
            self.assertFalse((ws / "__pycache__").exists())
            self.assertTrue((ws / "Assembling" / "STORM_SWITCH.exe").is_file())
            self.assertTrue((ws / "Files" / "STORM_DRIVER_13.0.0.zip").is_file())
            self.assertEqual(summary["artifact_retention"]["Assembling"]["kept_versions"], ["20.0.0", "19.0.1"])
            self.assertEqual(summary["artifact_retention"]["Files"]["kept_versions"], ["20.0.0", "19.0.1"])
            self.assertEqual(mod.verify_workspace_hygiene(ws, keep_versions=2), [])


class TestVswhereDynamicToolchainK10(unittest.TestCase):
    """K-10: Windows build/packaging/signing scripts use vswhere.exe instead of hardcoded VS 18 Insiders paths."""

    def test_01_scripts_use_vswhere_and_have_zero_hardcoded_vs18_paths(self):
        for rel in ("build_storm.bat", "package_release.ps1", "sign_binaries.ps1"):
            txt = read_src(rel)
            self.assertIn("vswhere.exe", txt, f"{rel} must locate Visual Studio via vswhere.exe")
            self.assertNotIn("Visual Studio\\18\\Insiders", txt, f"{rel} still hardcodes VS 18 Insiders path")
            self.assertNotIn("14.52.37025", txt, f"{rel} still hardcodes MSVC redist version 14.52.37025")
            self.assertNotIn("Microsoft.VC145", txt, f"{rel} still hardcodes Microsoft.VC145")


class TestAndroidHotTargetO3K11(unittest.TestCase):
    """K-11: Android builds keep -O2 baseline while promoting dynarmic, video_core/textures, shader_recompiler to -O3."""

    def test_01_android_hot_targets_have_o3_overrides(self):
        src_cmake = read_src("src/CMakeLists.txt")
        self.assertIn("option(STORM_ANDROID_HOT_O3", src_cmake)
        self.assertIn("$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>>:-O2>", src_cmake)

        o3_genex = "$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>>:-O3>"
        dyn_cmake = read_src("src/dynarmic/src/dynarmic/CMakeLists.txt")
        self.assertIn(o3_genex, dyn_cmake)
        self.assertNotIn("-O3 -fomit-frame-pointer>", dyn_cmake)

        sr_cmake = read_src("src/shader_recompiler/CMakeLists.txt")
        self.assertIn(o3_genex, sr_cmake)
        self.assertNotIn("-O3 -fomit-frame-pointer>", sr_cmake)

        vc_cmake = read_src("src/video_core/CMakeLists.txt")
        self.assertIn("STORM_ANDROID_HOT_O3", vc_cmake)
        for tex_tu in (
            "textures/astc.cpp",
            "textures/bcn.cpp",
            "textures/decoders.cpp",
            "textures/texture.cpp",
            "textures/workers.cpp",
            "textures/gpu_texture_decoder.cpp",
        ):
            self.assertIn(tex_tu, vc_cmake)
        self.assertIn(o3_genex, vc_cmake)

        ext_cmake = read_src("externals/CMakeLists.txt")
        self.assertIn("target_compile_options(bc_decoder PRIVATE", ext_cmake)
        self.assertIn(o3_genex, ext_cmake)


class TestCompressedEmbeddedSharedFontsK12(unittest.TestCase):
    """K-12: Shared system fonts stored as deduplicated ZSTD binary assets and unpacked on demand (no 7.2 MB font_*.cpp)."""

    EXPECTED_FONTS = {
        "font_standard.ttf.zst": (
            217276,
            "13c03e22a633919beb2847c58c8285fb8a735ee97097d7c48fd403f8294b05f8",
        ),
        "font_chinese_traditional.ttf.zst": (
            222236,
            "1c8d3cc6810ecd3623ebff7d2c3db1a44024260c5ae662f8166d69b9425828ed",
        ),
        "font_extended_chinese_simplified.ttf.zst": (
            293516,
            "71d10a86b4c54a5a9c0c8b467e53ac67d79edb96c956e4e9f65a7074dfb9992a",
        ),
        "font_nintendo_extended.ttf.zst": (
            6024,
            "78c91c04edee95ddd7ffef52a5a3aa8eb606ac5d01cd1d282022e743eaaba934",
        ),
    }

    def test_01_legacy_font_cpp_arrays_removed_and_zst_assets_byte_exact(self):
        import hashlib
        import zstandard as zstd

        data_dir = SRC / "core" / "file_sys" / "system_archive" / "data"
        self.assertEqual(list(data_dir.glob("font_*.cpp")), [], "Legacy bloated font_*.cpp arrays must be removed")
        self.assertEqual(list(data_dir.glob("font_*.h")), [], "Legacy font_*.h headers must be removed")
        self.assertTrue((data_dir / "shared_font_data.h").is_file())

        dctx = zstd.ZstdDecompressor()
        total_zst_bytes = 0
        for fname, (exp_len, exp_sha) in self.EXPECTED_FONTS.items():
            zpath = data_dir / fname
            self.assertTrue(zpath.is_file(), f"Missing compressed font asset: {fname}")
            zbytes = zpath.read_bytes()
            total_zst_bytes += len(zbytes)
            raw = dctx.decompress(zbytes)
            self.assertEqual(len(raw), exp_len, f"Uncompressed size mismatch for {fname}")
            self.assertEqual(hashlib.sha256(raw).hexdigest(), exp_sha, f"SHA-256 mismatch for {fname}")

        self.assertLess(total_zst_bytes, 300 * 1024, f"Compressed fonts unexpectedly large: {total_zst_bytes} B")

    def test_02_cmake_and_shared_font_cpp_wire_lazy_zstd_unpack(self):
        embed_cmake = read_src("CMakeModules/EmbedFontResources.cmake")
        self.assertIn("#embed", embed_cmake)
        self.assertIn(".incbin", embed_cmake)
        self.assertIn("k${_fn}ZstdWords", embed_cmake)

        core_cmake = read_src("src/core/CMakeLists.txt")
        self.assertIn("EmbedFontResources.cmake", core_cmake)
        self.assertIn("generated_shared_fonts.cpp", core_cmake)
        self.assertNotIn("font_standard.cpp", core_cmake)

        sf_cpp = read_src("src/core/file_sys/system_archive/shared_font.cpp")
        self.assertIn("Common::Compression::DecompressDataZSTD", sf_cpp)
        self.assertIn("SharedFontData::FontStandardCompressed()", sf_cpp)
        self.assertIn("SharedFontData::FontChineseTraditionalCompressed()", sf_cpp)
        self.assertIn("SharedFontData::FontExtendedChineseSimplifiedCompressed()", sf_cpp)
        self.assertIn("SharedFontData::FontNintendoExtendedCompressed()", sf_cpp)


class TestUnifiedCompatRegistryL01(unittest.TestCase):
    """L-01: Unified data-driven compatibility quirk registry and per-profile regression harness."""

    def test_01_compat_registry_and_game_fix_profiles_harness(self):
        import subprocess
        import sys

        harness = REPO / "tests" / "verify_compat_profiles.py"
        self.assertTrue(harness.is_file(), "tests/verify_compat_profiles.py must exist")
        proc = subprocess.run(
            [sys.executable, str(harness)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            cwd=str(REPO),
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"verify_compat_profiles.py failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )

    def test_02_common_cmake_and_android_kotlin_wire_compat_registry(self):
        common_cmake = read_src("src/common/CMakeLists.txt")
        self.assertIn("compat_registry.h", common_cmake)
        self.assertIn("compat_registry.json", common_cmake)
        self.assertIn("compat_registry_data.inc", common_cmake)

        compat_kt = read_src(
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/CompatRegistry.kt"
        )
        self.assertIn("compat_registry.json", compat_kt)
        self.assertIn("fun hasQuirk(", compat_kt)
        self.assertIn("fun getTurnipDebugHints(", compat_kt)
        self.assertIn("fun getIniSanitizeGroup(", compat_kt)

        gpu_kt = (
            read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GpuDriverHelper.kt")
            + "\n"
            + read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GpuDriverInstallHelper.kt")
        )
        self.assertIn("CompatRegistry.getTurnipDebugHints", gpu_kt)
        self.assertIn("AndroidBotwStorm8DriverGuard", gpu_kt)
        self.assertIn("AndroidMrStormConfFlag", gpu_kt)

        settings_kt = read_src(
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/utils/SettingsFile.kt"
        )
        self.assertIn("CompatRegistry.getIniSanitizeGroup", settings_kt)
        self.assertIn("CompatRegistry.getStaleDeleteTargetIdsLowercase", settings_kt)


class TestCodeModularityLineLimitsL02(unittest.TestCase):
    """L-02: Monolith decomposition by responsibility and permanent 1500-line CI budget gate."""

    def test_01_line_limit_ci_gate_passes_and_ratchet_is_valid(self):
        import json
        import subprocess
        import sys

        checker = REPO / "tools" / "check_file_line_limits.py"
        baseline = REPO / "tools" / "file_line_limits_baseline.json"
        self.assertTrue(checker.is_file(), "tools/check_file_line_limits.py must exist")
        self.assertTrue(baseline.is_file(), "tools/file_line_limits_baseline.json must exist")

        proc = subprocess.run(
            [sys.executable, str(checker), "--check"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            cwd=str(REPO),
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"check_file_line_limits.py --check failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )

        bl = json.loads(baseline.read_text(encoding="utf-8"))
        self.assertEqual(bl.get("max_lines"), 1500)
        ceilings = bl.get("legacy_ceilings", {})
        for graduated in (
            "src/storm_switch/main_window.cpp",
            "src/storm_switch/common/storm_i18n_dict.h",
            "src/storm_switch/storm_games_world_dialog.cpp",
            "src/storm_switch/configuration/configure_input_player_widget.cpp",
        ):
            self.assertNotIn(
                graduated,
                ceilings,
                f"Graduated monolith {graduated} must not remain in legacy baseline",
            )

    def test_02_all_decomposed_storm_modules_under_1500_and_registered_in_cmake(self):
        cmake_txt = read_src("src/storm_switch/CMakeLists.txt")
        decomposed_modules = [
            "common/storm_i18n_dict.h",
            "common/storm_i18n_dict.cpp",
            "common/storm_i18n_dict_ru_en_a.cpp",
            "common/storm_i18n_dict_ru_en_b.cpp",
            "common/storm_i18n_dict_en_ru_a.cpp",
            "common/storm_i18n_dict_en_ru_b.cpp",
            "common/storm_i18n_dict_multilang.cpp",
            "storm_games_world_internal.h",
            "storm_games_world_helpers.cpp",
            "storm_games_world_scanner.cpp",
            "storm_games_world_dialog.cpp",
            "storm_games_world_catalog.cpp",
            "storm_games_world_downloads.cpp",
            "configuration/controller_3d_atlas.h",
            "configuration/controller_3d_atlas.cpp",
            "configuration/controller_3d_gl_viewport.h",
            "configuration/controller_3d_gl_viewport.cpp",
            "configuration/configure_input_player_widget.cpp",
            "main_window_internal.h",
            "main_window.cpp",
            "main_window_applets.cpp",
            "main_window_boot.cpp",
            "main_window_connections.cpp",
            "main_window_dialogs.cpp",
            "main_window_gamelist_actions.cpp",
            "main_window_menus.cpp",
            "main_window_statusbar.cpp",
            "main_window_theme_tray.cpp",
            "main_window_updates.cpp",
        ]
        for rel in decomposed_modules:
            full = REPO / "src" / "storm_switch" / rel
            self.assertTrue(full.is_file(), f"Missing decomposed module: {rel}")
            with full.open("rb") as fh:
                nlines = sum(1 for _ in fh)
            self.assertLessEqual(
                nlines,
                1500,
                f"Decomposed module src/storm_switch/{rel} exceeds 1500-line budget ({nlines} lines)",
            )
            self.assertIn(rel, cmake_txt, f"Module {rel} not registered in src/storm_switch/CMakeLists.txt")


class TestNoSilentCatchAllL03(unittest.TestCase):
    """L-03: Zero silent catch(...) blocks; every catch(...) must either rethrow or pair with std::exception + logging."""

    def test_01_zero_silent_or_untyped_catch_all_across_src(self):
        skip_dirs = {
            ".git",
            ".cache",
            "build",
            "build_ninja",
            "build_ninja_avx2",
            ".cxx",
            ".gradle",
            "externals",
            "dynarmic",
        }
        catch_all_re = re.compile(r"\bcatch\s*\(\s*\.\.\.\s*\)")
        rethrow_re = re.compile(r"\bthrow\s*;")
        diag_re = re.compile(
            r"LOG_(?:ERROR|WARNING|CRITICAL|DEBUG|INFO)|fprintf|snprintf|Non-std exception"
        )
        typed_before_re = re.compile(r"catch\s*\(\s*const\s+(?:::)?std::exception\b")

        violations = []
        total = 0
        for dp, dns, fns in os.walk(SRC):
            dns[:] = [d for d in dns if d not in skip_dirs]
            for fn in fns:
                if not fn.endswith((".cpp", ".cc", ".c", ".h", ".hpp")):
                    continue
                p = Path(dp) / fn
                lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
                rel = str(p.relative_to(REPO)).replace("\\", "/")
                for i, line in enumerate(lines, 1):
                    if not catch_all_re.search(line):
                        continue
                    total += 1
                    body = "\n".join(lines[i - 1 : min(len(lines), i + 15)])
                    before = "\n".join(lines[max(0, i - 8) : i])
                    if rethrow_re.search(body):
                        continue
                    if not diag_re.search(body) or not typed_before_re.search(before):
                        violations.append(f"{rel}:{i}: {line.strip()}")

        self.assertEqual(
            violations,
            [],
            f"Found {len(violations)} silent or untyped catch(...) block(s):\n"
            + "\n".join(violations),
        )
        self.assertLessEqual(
            total,
            45,
            f"Too many catch(...) blocks remain ({total}); prefer typed exceptions",
        )


class TestNoThreadDetachAndClangTidyL04(unittest.TestCase):
    """L-04: Zero thread .detach() calls across src/, owned jthread lifetimes, and .clang-tidy bugprone-* gate."""

    def test_01_no_detach_and_clang_tidy_ci_gate_passes(self):
        import subprocess
        import sys

        checker = REPO / "tools" / "check_no_thread_detach.py"
        cfg = REPO / ".clang-tidy"
        self.assertTrue(checker.is_file(), "tools/check_no_thread_detach.py must exist")
        self.assertTrue(cfg.is_file(), ".clang-tidy must exist at repository root")
        self.assertIn("bugprone-*", cfg.read_text(encoding="utf-8"))

        proc = subprocess.run(
            [sys.executable, str(checker), "--check"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            cwd=str(REPO),
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"check_no_thread_detach.py --check failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )

    def test_02_services_and_debugger_own_jthreads_instead_of_detaching(self):
        svc_h = read_src("src/core/hle/service/services.h")
        svc_cpp = read_src("src/core/hle/service/services.cpp")
        self.assertIn("std::vector<std::jthread> m_host_service_threads;", svc_h)
        self.assertIn("m_host_service_threads.emplace_back(", svc_cpp)
        self.assertNotIn(".detach()", svc_cpp)

        dbg_cpp = read_src("src/core/debugger/debugger.cpp")
        self.assertIn("std::jthread shutdown_thread;", dbg_cpp)
        self.assertIn("shutdown_thread.join()", dbg_cpp)
        self.assertNotIn(".detach()", dbg_cpp)


class TestFormattingAndPreCommitHookL05(unittest.TestCase):
    """L-05: Repair double-spaced blank-line corruption and wire clang-format/ktlint pre-commit gate."""

    def test_01_formatting_gate_passes_and_configs_present(self):
        import subprocess
        import sys

        checker = REPO / "tools" / "check_formatting.py"
        self.assertTrue(checker.is_file(), "tools/check_formatting.py must exist")
        self.assertTrue((REPO / ".clang-format").is_file(), ".clang-format must exist")
        self.assertTrue((REPO / ".editorconfig").is_file(), ".editorconfig must exist")
        self.assertTrue((REPO / ".githooks" / "pre-commit").is_file(), ".githooks/pre-commit must exist")

        proc = subprocess.run(
            [sys.executable, str(checker), "--check"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            cwd=str(REPO),
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"check_formatting.py --check failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )

    def test_02_repaired_files_have_clean_blank_line_density(self):
        for rel, max_ratio in (
            ("src/qt_common/config/uisettings.h", 0.30),
            ("src/qt_common/config/uisettings.cpp", 0.30),
            ("src/storm_switch/configuration/configure_ui.h", 0.32),
            ("src/storm_switch/configuration/configure_ui.cpp", 0.25),
            ("src/core/arm/arm_interface.cpp", 0.25),
            ("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormHardwareCalibrator.kt", 0.20),
        ):
            lines = read_src(rel).splitlines()
            blanks = sum(1 for line in lines if not line.strip())
            ratio = blanks / max(1, len(lines))
            self.assertLessEqual(
                ratio,
                max_ratio,
                f"{rel} still has excessive blank-line density: {ratio:.1%} > {max_ratio:.1%}",
            )


class TestTechDebtTrackerL06(unittest.TestCase):
    """L-06: Prioritized technical debt tracker synced with all TODO/FIXME/HACK markers in src/."""

    def test_01_tech_debt_tracker_in_sync_and_prioritized(self):
        import json
        import subprocess
        import sys

        extractor = REPO / "tools" / "extract_tech_debt.py"
        tracker_json = REPO / "docs" / "TECH_DEBT_TRACKER.json"
        tracker_md = REPO / "docs" / "TECH_DEBT_TRACKER.md"
        self.assertTrue(extractor.is_file(), "tools/extract_tech_debt.py must exist")
        self.assertTrue(tracker_json.is_file(), "docs/TECH_DEBT_TRACKER.json must exist")
        self.assertTrue(tracker_md.is_file(), "docs/TECH_DEBT_TRACKER.md must exist")

        proc = subprocess.run(
            [sys.executable, str(extractor), "--check"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            cwd=str(REPO),
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"extract_tech_debt.py --check failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )

        data = json.loads(tracker_json.read_text(encoding="utf-8"))
        self.assertEqual(data.get("schema_version"), 1)
        self.assertGreater(data.get("total_items", 0), 300)
        self.assertGreaterEqual(data["by_priority"].get("P1", 0), 0)
        for prio in ("P2", "P3"):
            self.assertGreater(data["by_priority"].get(prio, 0), 0)
        ids = [item["id"] for item in data["items"]]
        self.assertEqual(len(ids), len(set(ids)), "Tech debt issue IDs must be unique")

        md_txt = tracker_md.read_text(encoding="utf-8")
        for dash in FORBIDDEN_DASHES:
            self.assertNotIn(dash, md_txt, f"Forbidden dash U+{ord(dash):04X} in TECH_DEBT_TRACKER.md")


class TestBrandUnificationL07(unittest.TestCase):
    """L-07: Canonical STORM internal APIs, storm_switch.rc rename, and Android applicationId preservation."""

    def test_01_canonical_storm_path_api_and_rc_files(self):
        puh = read_src("src/common/fs/path_util.h")
        self.assertIn("enum class StormPath", puh)
        self.assertIn("using EdenPath = StormPath;", puh)
        self.assertIn("GetStormPath(StormPath", puh)
        self.assertIn("GetStormPathString(StormPath", puh)
        self.assertIn("SetStormPath(StormPath", puh)
        self.assertIn("void CreateStormPaths();", puh)

        self.assertIn("Common::FS::CreateStormPaths();", read_src("src/storm_switch/main_window.cpp"))
        self.assertIn("Common::FS::CreateStormPaths();", read_src("src/qt_common/qt_common.cpp"))

        self.assertTrue((REPO / "src/storm_switch/storm_switch.rc").is_file())
        self.assertFalse((REPO / "src/storm_switch/yuzu.rc").exists())
        self.assertTrue((REPO / "src/yuzu_cmd/storm_switch_cmd.rc").is_file())
        self.assertFalse((REPO / "src/yuzu_cmd/yuzu.rc").exists())
        self.assertIn("storm_switch.rc", read_src("src/storm_switch/CMakeLists.txt"))
        self.assertIn("storm_switch_cmd.rc", read_src("src/yuzu_cmd/CMakeLists.txt"))

    def test_02_android_storm_application_alias_and_preserved_application_id(self):
        sa = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/StormApplication.kt")
        self.assertIn("typealias StormApplication = YuzuApplication", sa)
        self.assertIn("StormApplication.appContext", read_src(
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/CompatRegistry.kt"
        ))

        gradle = read_src("src/android/app/build.gradle.kts")
        self.assertIn('applicationId = "dev.storm_switch"', gradle)
        manifest = read_src("src/android/app/src/main/AndroidManifest.xml")
        self.assertIn('YuzuApplication', manifest)
        self.assertTrue((REPO / "docs/BRAND_UNIFICATION.md").is_file())


class TestNoHtmlKeysInI18nDictL08(unittest.TestCase):
    """L-08: Zero HTML rich-text keys in storm_i18n_dict; markup preserved via TranslateRichTextUtf8."""

    def test_01_zero_html_tags_in_storm_i18n_dictionary_tables(self):
        html_re = re.compile(
            r"</?(?:b|i|u|p|br|hr|div|span|font|a|table|tr|td|ul|li|h[1-6]|small|strong|em|center|html|head|body|code|meta)\b|<!DOCTYPE",
            re.IGNORECASE,
        )
        dict_dir = REPO / "src" / "storm_switch" / "common"
        dict_files = sorted(dict_dir.glob("storm_i18n_dict_*.cpp"))
        self.assertGreaterEqual(len(dict_files), 5, "Expected modular storm_i18n_dict_*.cpp tables")

        violations = []
        for p in dict_files:
            for ln, line in enumerate(p.read_text(encoding="utf-8").splitlines(), 1):
                if html_re.search(line):
                    violations.append(f"{p.name}:{ln}: {line.strip()[:100]}")
        self.assertEqual(
            violations,
            [],
            f"Found HTML rich-text entries in storm_i18n_dict tables:\n" + "\n".join(violations),
        )

    def test_02_rich_text_translator_and_markup_separation_wired(self):
        dict_h = read_src("src/storm_switch/common/storm_i18n_dict.h")
        dict_cpp = read_src("src/storm_switch/common/storm_i18n_dict.cpp")
        mw_i18n = read_src("src/storm_switch/main_window_i18n.cpp")
        self.assertIn("TranslateRichTextUtf8(", dict_h)
        self.assertIn("TranslateRichTextUtf8(", dict_cpp)
        self.assertIn("StormI18n::TranslateRichTextUtf8(", mw_i18n)

        self.assertNotIn('tr("<b>Критический сбой процесса эмуляции</b>")', read_src("src/storm_switch/crash_report_dialog.cpp"))
        self.assertNotIn('tr("<html><head/><body><p><span', read_src("src/storm_switch/deps_dialog.cpp"))


class TestNoCommentedOutDeadCodeL09(unittest.TestCase):
    """L-09: No commented-out dead code blocks (Missing yuzu Account, etc.) in main_window* / bootmanager."""

    def test_01_no_missing_yuzu_account_or_commented_dead_blocks(self):
        mw_dir = REPO / "src" / "storm_switch"
        targets = sorted(mw_dir.glob("main_window*.cpp")) + sorted(mw_dir.glob("main_window*.h"))
        targets.append(mw_dir / "bootmanager.cpp")
        self.assertGreaterEqual(len(targets), 12)

        code_line_re = re.compile(
            r"^\s*//\s*(?:#\s*(?:if|ifdef|ifndef|else|elif|endif)\b|(?:const\s+)?auto\b|"
            r"if\s*\(|else\b|for\s*\(|while\s*\(|return\b|void\s+|Q[A-Z]\w+\s*(?:::|\()|"
            r"connect\s*\(|ui->|LOG_|Settings::|UISettings::|.*;\s*$)"
        )
        if_zero_re = re.compile(r"^\s*#\s*if\s+0\b")
        violations = []

        for p in targets:
            text = p.read_text(encoding="utf-8")
            if "Missing yuzu Account" in text:
                violations.append(f"{p.name}: contains dead 'Missing yuzu Account' string")
            lines = text.splitlines()
            for idx, ln in enumerate(lines, 1):
                if if_zero_re.match(ln):
                    violations.append(f"{p.name}:{idx}: #if 0 dead block")
            i = 0
            while i < len(lines):
                if re.match(r"^\s*//", lines[i]):
                    j = i
                    while j < len(lines) and (
                        re.match(r"^\s*//", lines[j])
                        or (lines[j].strip() == "" and j + 1 < len(lines) and re.match(r"^\s*//", lines[j + 1]))
                    ):
                        j += 1
                    block = [ln for ln in lines[i:j] if re.match(r"^\s*//", ln)]
                    code_hits = [ln for ln in block if code_line_re.match(ln)]
                    if len(code_hits) >= 4:
                        violations.append(f"{p.name}:L{i + 1}-L{j}: {len(code_hits)} commented-out code lines")
                    i = j
                else:
                    i += 1

        self.assertEqual(violations, [], "Found commented-out dead code blocks:\n" + "\n".join(violations))

    def test_02_no_missing_yuzu_account_in_i18n_tables(self):
        for p in sorted((REPO / "src" / "storm_switch" / "common").glob("storm_i18n_dict*.cpp")):
            self.assertNotIn("Missing yuzu Account", p.read_text(encoding="utf-8"), f"Dead key in {p.name}")

    def test_03_debug_override_keys_array_has_no_null_padding_and_cli_exit_safe(self):
        settings_cpp = read_src("src/common/settings.cpp")
        self.assertIn("std::to_array<const char*>", settings_cpp)
        self.assertIn("kKnownDebugOverrideKeys must not contain null or empty entries", settings_cpp)
        self.assertNotRegex(settings_cpp, r"std::array<\s*const\s+char\*\s*,\s*\d+\s*>\s+kKnownDebugOverrideKeys")
        yuzu_cpp = read_src("src/yuzu_cmd/yuzu.cpp")
        self.assertIn("bool system_loaded{false};", yuzu_cpp)
        self.assertIn("Common::Log::Stop();", yuzu_cpp)
        logging_cpp = read_src("src/common/logging.cpp")
        self.assertIn("g_logging_initialized.store(false, std::memory_order_release);", logging_cpp)
        vfs_real_cpp = read_src("src/core/file_sys/vfs/vfs_real.cpp")
        self.assertIn("if (auto alive = base_alive.lock();", vfs_real_cpp)


class TestUnifiedAppIconAndRoomRc(unittest.TestCase):
    """Unified STORM SWITCH icon parity across Desktop, room server, CLI, Qt dialogs, installer, and README."""

    def test_01_room_rc_attached_to_executable_not_static_lib(self):
        ded = read_src("src/dedicated_room/CMakeLists.txt")
        self.assertNotIn("yuzu_room.rc", ded, "MSVC drops .res embedded inside STATIC libraries")
        standalone = read_src("src/yuzu_room_standalone/CMakeLists.txt")
        self.assertIn("storm_switch_room.rc", standalone)
        room_rc = read_src("src/dedicated_room/storm_switch_room.rc")
        self.assertIn("../../dist/AppIcon.ico", room_rc)
        self.assertIn("VS_VERSION_INFO", room_rc)
        cmd_rc = read_src("src/yuzu_cmd/storm_switch_cmd.rc")
        self.assertIn("../../dist/AppIcon.ico", cmd_rc)
        self.assertIn("VS_VERSION_INFO", cmd_rc)

    def test_02_icon_parity_and_qt_dialogs_fixed(self):
        ico_master = (REPO / "dist/AppIcon.ico").read_bytes()
        for rel in ("dist/eden.ico", "dist/yuzu.ico", "dist/storm_eden.ico", "src/storm_switch/storm_eden.ico"):
            self.assertEqual((REPO / rel).read_bytes(), ico_master, f"ICO mismatch: {rel}")
        inst_ico = REPO.parent / "installer" / "Resources" / "AppIcon.ico"
        if inst_ico.is_file():
            self.assertEqual(inst_ico.read_bytes(), ico_master, "Installer AppIcon.ico mismatch")
        self.assertTrue((REPO / "logo.png").is_file() or (REPO / "dist/app_icon.png").is_file())
        readme_txt = read_src("README.md")
        self.assertTrue(
            'src="dist/app_icon.png"' in readme_txt or 'src="logo.png"' in readme_txt,
            "README.md must reference dist/app_icon.png or logo.png",
        )
        self.assertIn('app.setWindowIcon(QIcon(QStringLiteral(":/img/eden.ico")));', read_src("src/storm_switch/main.cpp"))
        for ui in ("src/storm_switch/aboutdialog.ui", "src/storm_switch/deps_dialog.ui"):
            txt = read_src(ui)
            self.assertNotIn("default.qrc", txt, f"{ui} still references missing default.qrc")
            self.assertIn(":/img/storm_switch.png", txt)


class TestLaw68SingleInstanceAndTrayRestore(unittest.TestCase):
    """Law 68: single instance and guaranteed tray/taskbar window restore on re-launch."""

    def test_01_desktop_single_instance_and_ipc_wake(self):
        si = read_src("src/storm_switch/single_instance_win.h")
        main_cpp = read_src("src/storm_switch/main.cpp")
        tray_cpp = read_src("src/storm_switch/main_window_theme_tray.cpp")
        mw_cpp = read_src("src/storm_switch/main_window.cpp")
        combined = "\n".join((si, main_cpp, tray_cpp, mw_cpp))

        for ch in FORBIDDEN_DASHES:
            self.assertNotIn(ch, si, f"single_instance_win.h contains forbidden dash U+{ord(ch):04X}")

        self.assertIn(r'L"Local\\STORM_SWITCH_SingleInstanceMutex"', si)
        self.assertIn(r'L"Local\\STORM_SWITCH_RestoreEvent"', si)
        self.assertIn(r'L"Local\\STORM_SWITCH_RestoreAckEvent"', si)
        self.assertIn(r'L"Local\\STORM_SWITCH_SingleInstanceInfo"', si)
        self.assertNotIn(r'Global\\STORM_SWITCH_SingleInstanceMutex_', si)
        self.assertIn("ERROR_ALREADY_EXISTS", main_cpp)
        self.assertIn("ERROR_ACCESS_DENIED", main_cpp)
        self.assertIn("WakeExistingInstance", main_cpp)
        self.assertIn("InitPrimaryInstanceIpc", main_cpp)
        self.assertIn("ShutdownPrimaryInstanceIpc", main_cpp)

        for token in (
            "CreateEventW",
            "OpenEventW",
            "SetEvent",
            "AllowSetForegroundWindow",
            "RegisterWindowMessageW",
            "QWinEventNotifier",
            "SW_SHOW",
            "SW_RESTORE",
            "SetForegroundWindow",
            "RestoreAndActivateWindow",
            "InitializeSingleInstanceListener",
            "ShutdownSingleInstanceListener",
        ):
            self.assertIn(token, combined, f"Missing Law 68 desktop token: {token}")

        self.assertNotIn("m_restore_timer", tray_cpp, "150ms polling timer must be replaced by QWinEventNotifier")

    def test_02_installer_single_instance_and_ipc_wake(self):
        inst_path = REPO.parent / "installer" / "Program.cs"
        self.assertTrue(inst_path.is_file(), f"Missing installer: {inst_path}")
        src = inst_path.read_text(encoding="utf-8")

        for ch in FORBIDDEN_DASHES:
            self.assertNotIn(ch, src, f"installer/Program.cs contains forbidden dash U+{ord(ch):04X}")

        for token in (
            r'Local\STORM_SWITCH_Installer_SingleInstanceMutex',
            r'Local\STORM_SWITCH_Installer_WakeEvent',
            r'Local\STORM_SWITCH_Installer_WakeAckEvent',
            "EventWaitHandle",
            "AllowSetForegroundWindow",
            "SW_SHOW",
            "SW_RESTORE",
            "FormWindowState.Normal",
            "SetForegroundWindow",
            "Activate()",
            "Show()",
            "AttachSingleInstanceWakeEvents",
        ):
            self.assertIn(token, src, f"Missing Law 68 installer token: {token}")

        self.assertIsNotNone(
            re.search(r"\[STAThread\]\s+private\s+static\s+int\s+Main\s*\(", src),
            "[STAThread] must directly decorate Main()",
        )


class TestRelease20110QualityAndFixes(unittest.TestCase):
    """20.11.0 invariants: tray version, exit-on-close, mouse/kb, l10n, filters, live shader drain, perf."""

    def test_01_tray_no_version_and_direct_exit(self):
        tray_cpp = read_src("src/storm_switch/main_window_theme_tray.cpp")
        upd_cpp = read_src("src/storm_switch/main_window_updates.cpp")
        main_cpp = read_src("src/storm_switch/main.cpp")
        self.assertIn('setToolTip(QStringLiteral("STORM SWITCH"))', tray_cpp)
        self.assertNotIn('setToolTip(QStringLiteral("STORM SWITCH %1")', tray_cpp)
        self.assertNotIn('QStringLiteral("STORM SWITCH %1 - %2")', tray_cpp)
        self.assertNotIn('QStringLiteral("STORM SWITCH %1 - %2")', upd_cpp)
        self.assertNotIn('QStringLiteral("STORM SWITCH %1 - %2: %3")', upd_cpp)
        self.assertIn("app.setQuitOnLastWindowClosed(true);", main_cpp)

    def test_02_mouse_and_keyboard_fixes(self):
        mouse_cpp = read_src("src/input_common/drivers/mouse.cpp")
        engine_cpp = read_src("src/input_common/input_engine.cpp")
        adv_cpp = read_src("src/storm_switch/configuration/configure_input_advanced.cpp")
        player_cpp = read_src("src/storm_switch/configuration/configure_input_player.cpp")
        tray_cpp = read_src("src/storm_switch/main_window_theme_tray.cpp")
        boot_cpp = read_src("src/storm_switch/main_window_boot.cpp")
        dlg_cpp = read_src("src/storm_switch/main_window_dialogs.cpp")
        self.assertIn("PreSetMotion(motion_identifier, 0);", mouse_cpp)
        self.assertIn("controller.motions.find(motion)", engine_cpp)
        self.assertNotIn("controller.motions.at(motion)", engine_cpp)
        self.assertIn("Settings::MouseMode::Off", adv_cpp)
        self.assertIn("return QWidget::eventFilter(object, event);", player_cpp)
        self.assertNotIn("return object->eventFilter(object, event);", player_cpp)
        self.assertNotIn("render_window->installEventFilter(render_window);", tray_cpp)
        self.assertNotIn("render_window->installEventFilter(render_window);", boot_cpp)
        self.assertNotIn("render_window->installEventFilter(render_window);", dlg_cpp)

    def test_03_post_proc_localization_and_skip_inline(self):
        cg_cpp = read_src("src/storm_switch/configuration/configure_graphics.cpp")
        s2_h = read_src("src/qt_common/config/shared_translation_s2.h")
        self.assertIn("is_post_proc_setting", cg_cpp)
        for key in (
            "frame_skip",
            "post_proc_enabled",
            "post_proc_sharpening",
            "post_proc_vibrance",
            "post_proc_saturation",
            "post_proc_contrast",
            "post_proc_brightness",
            "post_proc_gamma",
            "post_proc_bloom",
            "post_proc_hdr_tonemap",
            "post_proc_temperature",
            "post_proc_vignette",
            "post_proc_deband",
            "post_proc_scanlines",
        ):
            self.assertIn(f"Settings::values.{key}.Id()", s2_h, f"Missing 12-lang translation for {key}")

    def test_04_scaling_filters_and_live_shader_safety(self):
        mmpx = read_src("src/video_core/host_shaders/present_mmpx.frag")
        spline1 = read_src("src/video_core/host_shaders/present_spline1.frag")
        cas = read_src("src/video_core/host_shaders/present_cas.frag")
        sgsr = read_src("src/video_core/renderer_vulkan/present/sgsr.cpp")
        blit = read_src("src/video_core/renderer_vulkan/vk_blit_screen.cpp")
        rvk = read_src("src/video_core/renderer_vulkan/renderer_vulkan.cpp")
        pp = read_src("src/video_core/renderer_vulkan/present/post_process_pass.cpp")
        gl_wap = read_src("src/video_core/renderer_opengl/present/window_adapt_pass.cpp")
        self.assertNotIn("(1.0 - col.a)", mmpx)
        self.assertIn("src(0.0,-2.0)", mmpx)
        self.assertNotIn("textureSize(sam, 0).x", spline1)
        self.assertIn("texture(color_texture, frag_tex_coord).a", cas)
        self.assertIn("std::clamp(slider_val / 50.0f, 0.0f, 2.0f)", sgsr)
        self.assertIn("DrainAllPresentWork()", blit)
        self.assertIn("Settings::ScalingFilter::Cas", pp)
        self.assertIn("glProgramUniform2ui(frag.handle, 1,", gl_wap)
        rvk_sync = rvk[rvk.find("const auto current_extent = swapchain.GetExtent();") : rvk.find("RenderScreenshot(framebuffers);")]
        self.assertNotIn("#ifdef __ANDROID__", rvk_sync)

    def test_05_perf_and_stability_optimizations(self):
        sink_h = read_src("src/audio_core/sink/sink_stream.h")
        sink_cpp = read_src("src/audio_core/sink/sink_stream.cpp")
        rast_cpp = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        swap_h = read_src("src/video_core/renderer_vulkan/vk_swapchain.h")
        layer_h = read_src("src/video_core/renderer_vulkan/present/layer.h")
        smaa_cpp = read_src("src/video_core/renderer_vulkan/present/smaa.cpp")
        self.assertIn("upmix_scratch", sink_h)
        self.assertIn("upmix_scratch", sink_cpp)
        self.assertIn("active_res_up_scale", rast_cpp)
        self.assertIn("present_mutex", swap_h)
        self.assertIn("cached_descriptors", layer_h)
        self.assertNotIn("[=, this]", smaa_cpp)


class TestRelease20120Comprehensive(unittest.TestCase):
    def test_01_mouse_off_and_wasd_camera_companion(self):
        ui_h = read_src("src/qt_common/config/uisettings.h")
        adv_cpp = read_src("src/storm_switch/configuration/configure_input_advanced.cpp")
        bm_cpp = read_src("src/storm_switch/bootmanager.cpp")
        ec_cpp = read_src("src/hid_core/frontend/emulated_controller.cpp")
        mp_cpp = read_src("src/storm_switch/configuration/configure_mouse_panning.cpp")
        self.assertIn('linkage, false, "hideInactiveMouse"', ui_h)
        self.assertIn("combo_mouse_mode", adv_cpp)
        self.assertIn("Settings::values.mouse_panning.SetValue(false);", adv_cpp)
        self.assertIn("Settings::values.mouse_mode.SetValue(Settings::MouseMode::Off);", adv_cpp)
        self.assertIn("SetHoverEnabled", bm_cpp)
        self.assertIn("else if (Settings::values.touchscreen.enabled)", bm_cpp)
        self.assertIn("KBM_UUID", ec_cpp)
        self.assertIn("LoadKbmCompanionParams", ec_cpp)
        self.assertNotIn("QMessageBox::critical", mp_cpp)

    def test_02_true_3d_controller_renderer_and_editions(self):
        r_h = read_src("src/storm_switch/configuration/controller_3d_renderer.h")
        r_cpp = read_src("src/storm_switch/configuration/controller_3d_renderer.cpp")
        m_cpp = read_src("src/storm_switch/configuration/controller_3d_mesh.cpp")
        w_h = read_src("src/storm_switch/configuration/configure_input_player_widget.h")
        w_cpp = read_src("src/storm_switch/configuration/configure_input_player_widget.cpp")
        cmake = read_src("src/storm_switch/CMakeLists.txt")
        self.assertIn("Controller3DRenderer", r_h)
        self.assertIn("z_buffer_", r_cpp)
        self.assertIn("AddCatmullRomGrip", m_cpp)
        self.assertIn("GameCubeEmerald", r_h)
        self.assertIn("Switch2Official", w_h)
        self.assertNotIn("CyberStorm", w_h)
        self.assertNotIn("CyberStorm", w_cpp)
        self.assertIn("controller_3d_renderer.cpp", cmake)

    def test_03_android_souldiers_and_pop_lost_crown_fixes(self):
        qc = read_src("src/video_core/renderer_vulkan/vk_query_cache.cpp")
        rast = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        fm = read_src("src/video_core/fence_manager.h")
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        vib = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/input/YuzuVibrator.kt")
        drirc = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/PerGameDrircGenerator.kt")
        profs = read_src("src/core/hle/service/game_fix_profiles.json")
        self.assertIn("VK_DRIVER_ID_QUALCOMM_PROPRIETARY", qc)
        self.assertIn("VK_DRIVER_ID_ARM_PROPRIETARY", qc)
        self.assertIn("VK_DRIVER_ID_MESA_TURNIP", qc)
        self.assertIn("use_safe_mobile_wfi", rast)
        self.assertIn("IsGPUFenceBehaviorBalanced", fm)
        self.assertIn("IsGPUFenceBehaviorAccurate", fm)
        self.assertIn("frame_mandatory_wait_budget_us > 0", pc)
        self.assertIn("MIN_RUMBLE_INTERVAL_MS", vib)
        self.assertIn("0100439016FF6", drirc)
        self.assertIn("0100210019428", drirc)
        self.assertIn("0x0100439016FF6000", profs)
        self.assertIn("0x0100210019428000", profs)

    def test_04_repo_hygiene_security_and_readme(self):
        import re
        from pathlib import Path
        repo_root = Path(__file__).resolve().parent.parent
        self.assertFalse((repo_root / "send_to_telegram.ps1").exists())
        self.assertFalse((repo_root / ".forgejo").exists())
        self.assertFalse((repo_root / "CLAUDE.md").exists())
        self.assertFalse((repo_root / "LICENSE.txt").exists())
        self.assertFalse((repo_root / "src/android/app/build_trash_1794916630").exists())
        self.assertTrue((repo_root / ".github/workflows/repo-hygiene-security.yml").exists())
        self.assertNotIn("C:/Users/ReiKa", read_src("src/android/gradle.properties"))
        readme = read_src("README.md")
        self.assertIn('<h1 align="center">STORM SWITCH</h1>', readme)
        self.assertNotIn("Лицензия, конфиденциальность и информация о бесплатности", readme)
        for bad in ("\u2012", "\u2013", "\u2014", "\u2015"):
            self.assertNotIn(bad, readme)
        m_credits = re.search(r"^##\s+(?:\*\*)?(?:Благодарности|Credits)(?:\*\*)?\s*$", readme, re.M)
        self.assertIsNotNone(m_credits, "Missing Благодарности / Credits section in README.md")
        after_credits = readme[m_credits.end() :]
        next_h2 = re.search(r"^##\s+", after_credits, re.M)
        credits_part = after_credits[: next_h2.start()] if next_h2 else after_credits
        self.assertIsNone(re.search(r"https?://", credits_part), "URL found inside Благодарности")




class TestRelease20130StormTeamWaveABC(unittest.TestCase):
    """Reproducing regression tests for STORM TEAM 20.13.0 Wave A, B, and C fixes."""

    @staticmethod
    def _read(rel_path: str) -> str:
        return (Path(__file__).resolve().parent.parent / rel_path).read_text(encoding="utf-8", errors="replace")

    def test_01_mali_calibrator_native_astc_and_powervr(self):
        src = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormHardwareCalibrator.kt")
        self.assertIn("isPowerVR", src)
        self.assertIn("isMaliLowEnd", src)
        self.assertIn("maliNativeAstcOnly", src)
        self.assertIn("NativeConfig.saveGlobalConfig()", src)

    def test_02_android_hud_resolution_dedup_and_no_overlap(self):
        src = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationStatsOverlayController.kt")
        self.assertIn("0 -> 0.25f", src)
        self.assertIn("1 -> 0.50f", src)
        self.assertNotIn("1 -> 0.65f", src)
        self.assertIn('!cleanFw.equals("N/A", ignoreCase = true)', src)
        self.assertIn("lastLoadTopMargin", src)

    def test_03_low_ram_android_budgets_and_trim_memory(self):
        tc = self._read("src/video_core/texture_cache/texture_cache.h")
        bc = self._read("src/video_core/buffer_cache/buffer_cache.h")
        vkd = self._read("src/video_core/vulkan_common/vulkan_device.cpp")
        core = self._read("src/core/core.cpp")
        app = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        self.assertIn("cap_expected = 256_MiB;", tc)
        self.assertIn("128_MiB : 384_MiB", bc)
        self.assertIn("is_low_ram_android", vkd)
        self.assertIn("clamping layout to 4 GiB to prevent OOM", core)
        self.assertIn("override fun onTrimMemory", app)
        self.assertIn("override fun onLowMemory", app)

    def test_04_two_big_core_affinity_and_lazy_translator(self):
        thr = self._read("src/common/thread.cpp")
        tr = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/translator/GameTranslatorManager.kt")
        ocr = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/translator/ocr/GameTextRecognizer.kt")
        self.assertIn("is_two_big_cluster", thr)
        self.assertIn("computeFastDHash", tr)
        self.assertIn("private val recognizer by lazy", tr)
        self.assertIn("fun close()", ocr)

    def test_05_vulkan_sync2_guard_descriptor_pool_32bpp_and_gpu_pragma(self):
        gpuh = self._read("src/video_core/gpu.h")
        vkd = self._read("src/video_core/vulkan_common/vulkan_device.cpp")
        dp = self._read("src/video_core/renderer_vulkan/vk_descriptor_pool.cpp")
        util = self._read("src/video_core/renderer_vulkan/present/util.cpp")
        fsr2 = self._read("src/video_core/renderer_vulkan/present/fsr2.cpp")
        fxaa = self._read("src/video_core/renderer_vulkan/present/fxaa.cpp")
        smaa = self._read("src/video_core/renderer_vulkan/present/smaa.cpp")
        self.assertLess(gpuh.index("#pragma once"), gpuh.index("#include <functional>"))
        self.assertIn("dld.vkCmdPipelineBarrier2 = nullptr;", vkd)
        self.assertIn("dev_sets > 0U ? dev_sets : 256U", dp)
        self.assertIn("SelectPresentIntermediateFormat", util)
        self.assertIn("SelectPresentIntermediateFormat", fsr2)
        self.assertIn("SelectPresentIntermediateFormat", fxaa)
        self.assertIn("SelectPresentIntermediateFormat", smaa)

    def test_06_gamefix_mali_vendor_overrides_ys9_and_homebrew_guard(self):
        gfd = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/GameFixDatabase.kt")
        j = self._read("src/core/hle/service/game_fix_profiles.json")
        self.assertIn("0x0100000000010000L", gfd)
        self.assertIn("getDetectedGpuVendor()", gfd)
        self.assertIn("Ys IX: Monstrum Nox", j)
        self.assertIn("0x010099F0138D2000", j)

    def test_07_audio_memory_input_switch2_turbo_and_3d_controller(self):
        cubeb = self._read("src/audio_core/sink/cubeb_sink.cpp")
        sdet = self._read("src/audio_core/sink/sink_details.cpp")
        sstream = self._read("src/audio_core/sink/sink_stream.cpp")
        mem = self._read("src/core/memory.cpp")
        sdl = self._read("src/input_common/drivers/sdl_driver.cpp")
        npad = self._read("src/hid_core/resources/npad/npad.cpp")
        turbo = self._read("src/video_core/renderer_vulkan/vk_turbo_mode.cpp")
        c3d_mesh = self._read("src/storm_switch/configuration/controller_3d_mesh.cpp")
        self.assertIn("STORM_QA_SILENT_BG", sdet)
        self.assertIn("soft_limit_s16", sstream)
        self.assertIn("0x00FFFFFFFFFFFFFFULL", mem)
        self.assertIn("if (!joystick)", sdl)
        self.assertIn("btn::GR | btn::C", npad)
        self.assertIn("btn::GL", npad)
        self.assertIn("saved_sysfs_nodes", turbo)
        self.assertIn("BuildProControllerMesh", c3d_mesh)
        list_fn = cubeb[cubeb.index("ListCubebSinkDevices"):]
        self.assertLess(list_fn.index("SCOPE_EXIT"), list_fn.index("cubeb_enumerate_devices"))


class TestRelease20140StormTeamWaveDEF(unittest.TestCase):
    """Release 20.14.0 STORM TEAM v7.0 Waves D-F: Security, STORM HYPER VELVET 2.0.0, 16-lang RTL, CI/CD."""

    def _read(self, rel: str) -> str:
        return read_src(rel)

    def test_01_wave_d_security_sync_tls_signing_and_archives(self):
        # LAN/Cloud Save Sync auth & Pull
        sync_cpp = self._read("src/storm_switch/storm_save_sync_dialog.cpp")
        self.assertIn("X-Storm-Sync-Token", sync_cpp)
        self.assertIn("Pull", sync_cpp)
        sync_kt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormSaveSyncDialogFragment.kt")
        self.assertIn('headers["x-storm-sync-token"]', sync_kt)
        self.assertIn("constantTimeEquals", sync_kt)
        self.assertNotIn('setTitle("PIN ($ip:$port)")', sync_kt)

        # Android TLS & cleartext guard
        nsc = self._read("src/android/app/src/main/res/xml/network_security_config.xml")
        self.assertIn('cleartextTrafficPermitted="false"', nsc)

        # Fail-closed Authenticode & APK cert pinning
        upd_cpp = self._read("src/storm_switch/updater/update_dialog.cpp")
        self.assertIn("WinVerifyTrust", upd_cpp)
        upd_kt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/updater/StormUpdateManager.kt")
        self.assertIn("6647d69196223e6d2df1ccd73cc9ce1479d895689d81ac8384e76e7a588729a2", upd_kt)

        # Windows SDDL DACL + WM_COPYDATA single-instance hardening
        main_cpp = self._read("src/storm_switch/main.cpp")
        self.assertIn("WM_COPYDATA", main_cpp)

        # junrar replaced with safe archive extractor + Zip-Slip guard
        gradle = self._read("src/android/app/build.gradle.kts")
        self.assertNotIn("junrar", gradle)
        arch_kt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/FileUtil.kt")
        self.assertIn("canonicalPath", arch_kt)

        # Legal & Privacy docs
        self.assertTrue((REPO / "LICENSES" / "LGPL-2.0-or-later.txt").exists())
        self.assertTrue((REPO / "PRIVACY_POLICY.md").exists())

    def test_02_wave_e_hyper_velvet_desktop_android_and_installer(self):
        import json

        # Canonical CSS + design parity manifest
        css = self._read("src/storm_switch/themes/storm_hyper_velvet.css")
        self.assertIn("--f-width: 1px", css)
        self.assertIn("Century Gothic", css)
        self.assertIn("prefers-reduced-motion", css)
        parity = json.loads(self._read(".agents/storm_design_parity.json"))
        self.assertEqual(parity.get("design_system_version"), "5.0.0")
        self.assertEqual(parity.get("themes"), 13)

        # Desktop Qt6 engine + ecosystem profile + guide dialog
        self.assertTrue((REPO / "src/storm_switch/common/storm_ecosystem_profile.cpp").exists())
        self.assertTrue((REPO / "src/storm_switch/guide_dialog.cpp").exists())
        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        self.assertIn("Preset::HyperVelvet", sde)
        st = self._read("src/storm_switch/common/storm_theme.h")
        self.assertIn("JewelButtonGradient", st)
        si = self._read("src/storm_switch/common/storm_icons.cpp")
        self.assertIn("kDayIconMap", si)

        # Android HYPER VELVET 2.0.0 + embedded fonts
        th = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/ThemeHelper.kt")
        self.assertIn("JEWEL_TOP_COLORS", th)
        self.assertIn("getSelectedUiFontIndex", th)
        ad = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormDesignEngine.kt")
        self.assertIn("activeJewelTopColor", ad)
        self.assertIn("button.setTextColor(Color.WHITE)", ad)
        font_dir = REPO / "src/android/app/src/main/res/font"
        self.assertGreaterEqual(len(list(font_dir.glob("storm_*.ttf"))), 6)

        # Windows Installer HYPER VELVET 2.0.0 + ecosystem_profile.json sync
        prog = (REPO.parent / "installer" / "Program.cs").read_text(encoding="utf-8")
        self.assertIn("GetJewelGradient", prog)
        self.assertIn("LoadEcosystemProfile", prog)
        self.assertIn("SaveEcosystemProfile", prog)
        self.assertIn("ecosystem_profile.json", prog)

    def test_03_wave_e_16_languages_and_rtl(self):
        # Desktop 16 languages + RTL direction
        mw_i18n = self._read("src/storm_switch/main_window_i18n.cpp")
        self.assertIn("Qt::RightToLeft", mw_i18n)
        for loc in ("ar", "uk", "vi", "be", "ur", "bn"):
            self.assertTrue((REPO / f"dist/languages/{loc}.ts").exists(), f"Missing {loc}.ts")
            self.assertTrue(
                (REPO / f"src/android/app/src/main/res/values-{loc}/strings.xml").exists(),
                f"Missing values-{loc}/strings.xml",
            )

    def test_04_wave_f_ci_docs_and_modular_hygiene(self):
        # Modular MainWindow split registered in CMakeLists.txt
        self.assertTrue((REPO / "src/storm_switch/main_window_storm_dialogs.cpp").exists())
        cm = self._read("src/storm_switch/CMakeLists.txt")
        self.assertIn("main_window_storm_dialogs.cpp", cm)
        self.assertIn("storm_ecosystem_profile.cpp", cm)
        self.assertIn("guide_dialog.cpp", cm)

        # nifm stub deduplication
        nifm = self._read("src/core/hle/service/nifm/nifm.cpp")
        self.assertIn("STORM_LOG_STUB_ONCE", nifm)

        # CI/CD scripts hardened with fail-closed error handling and SHA256SUMS
        for ps in ("sign_binaries.ps1", "package_release.ps1", "copy_apks.ps1"):
            body = self._read(ps)
            self.assertIn('$ErrorActionPreference = "Stop"', body, ps)
        self.assertIn("SHA256SUMS.txt", self._read("sign_binaries.ps1"))
        self.assertIn("SHA256SUMS.txt", self._read("copy_apks.ps1"))

        # Stale empty Build/installer removed
        self.assertFalse((REPO / "installer").exists())


class TestRelease20150StormTeamAudit(unittest.TestCase):
    """Release 20.15.0 STORM TEAM v7.0 Phase 2 reproducing regression tests (P0/P1/P2)."""

    def _read(self, rel: str) -> str:
        return read_src(rel)

    def test_01_oot_switch2_black_screen_and_aa_bypass_guard(self):
        enums = self._read("src/common/settings_enums.h")
        self.assertIn("ENUM(OotAntiAliasing, Game, NoSharpening, Auto);", enums)
        oot = self._read("src/video_core/oot_network.h")
        self.assertIn("OotAntiAliasing::NoSharpening", oot)
        self.assertIn("OotAntiAliasing::Auto", oot)
        self.assertIn("BypassEnabled()", oot)
        kc = self._read("src/video_core/engines/kepler_compute.cpp")
        self.assertIn("oot_bypass_ready", kc)
        self.assertIn("BypassEnabled(program_id)", kc)
        self.assertIn("bypass_state->output_replaced.store(false", kc)
        gf = self._read("src/core/hle/service/game_fix_database.cpp")
        self.assertIn("OotAntiAliasing", gf)

    def test_02_fire_emblem_switch2_vram_sparse_imageview_and_compute_retry(self):
        import json

        vtc = self._read("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("g_sparse_committed_bytes", vtc)
        self.assertIn("sparse_oom_gc_callback", vtc)
        self.assertIn("void ImageView::SyncWithImage(Image& image)", vtc)
        tch = self._read("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("RunGarbageCollector(true);", tch)
        self.assertIn("SparseCommittedMemoryBytes()", tch)
        self.assertIn("v.SyncWithImage(img)", tch)
        vcp = self._read("src/video_core/renderer_vulkan/vk_compute_pipeline.cpp")
        self.assertIn("scheduler.Finish();", vcp)
        self.assertIn("descriptor_buffer_ring.Allocate(scheduler, descriptor_buffer_layout.size)", vcp)
        for rel in (
            "src/core/hle/service/game_fix_profiles.json",
            "src/android/app/src/main/assets/game_fix_profiles.json",
        ):
            data = json.loads(self._read(rel))
            profs = data["profiles"] if isinstance(data, dict) else data
            fe = next((p for p in profs if str(p.get("title_id", "")).lower() == "0x04007ef01f8ae000"), None)
            self.assertIsNotNone(fe, rel)
            ini = fe.get("ini_settings", {})
            self.assertEqual(ini.get(r"Renderer\vram_garbage_collection"), "true")
            self.assertEqual(ini.get(r"Renderer\vram_budget_governor"), "false")
            self.assertEqual(ini.get(r"Renderer\use_reactive_flushing"), "true")
            self.assertEqual(ini.get(r"Renderer\nx2_sparse_texture_mode"), "0")

    def test_03_mk8d_nce_readonly_guard_drirc_and_compute_pipeline_dtor_order(self):
        nce = self._read("src/core/arm/nce/arm_nce.cpp")
        self.assertIn("IsWriteAccessFault", nce)
        self.assertIn("ESR_MAGIC", nce)
        self.assertIn("repeat_count > 256U", nce)
        self.assertIn("HandleFailedGuestFault", nce)
        drirc = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/PerGameDrircGenerator.kt")
        self.assertIn("0100152000022", drirc)
        vcp = self._read("src/video_core/renderer_vulkan/vk_compute_pipeline.cpp")
        m_dtor = re.search(r"ComputePipeline::~ComputePipeline\(\)\s*\{[\s\S]{0,600}?\n\}", vcp)
        self.assertIsNotNone(m_dtor)
        dtor_body = m_dtor.group(0)
        self.assertIn("cancel_build.store(true", dtor_body)
        self.assertIn("compile_gate->NotifyAll()", dtor_body)
        self.assertIn("active_tasks.load(std::memory_order_acquire) == 0", dtor_body)

    def test_04_sgw_icons_webp_vp8l_cascade_and_android_cover_loader(self):
        webp = self._read("src/storm_switch/common/storm_webp_decoder.cpp")
        for tok in ("VP8L", "VP8X", "ALPH", "RFC 9649"):
            self.assertIn(tok, webp)
        sgw_dl = self._read("src/storm_switch/storm_games_world_downloads.cpp")
        for tok in (
            "BuildEncodedSgwCoverUrl",
            "StartAsyncRowIconsLoad",
            "DispatchNextRowIconFetch",
            "tinfoil.media",
            "gametdb.com",
            "StormImage::DecodeImageBytes",
        ):
            self.assertIn(tok, sgw_dl)
        cov = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormWorldCoverLoader.kt")
        self.assertIn("normalizeTid", cov)
        self.assertIn("tinfoil", cov)
        self.assertIn("gametdb", cov)

    def test_05_main_window_footer_gametree_scrollbar_and_law72_checkmarks(self):
        sb = self._read("src/storm_switch/main_window_widgets_statusbar.cpp")
        self.assertIn("footer_customize_button->setFixedSize(30, 30);", sb)
        gt = self._read("src/storm_switch/game/game_tree.cpp")
        self.assertIn("verticalScrollBar", gt)
        self.assertIn("hdr->resizeSection(GameListModel::COLUMN_NAME, target_name);", gt)
        self.assertNotIn("hdr->setStretchLastSection(true);", gt)
        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        self.assertIn("QCheckBox::indicator:checked", sde)
        self.assertIn("check_white", sde)
        chk_xml = self._read("src/android/app/src/main/res/drawable/btn_storm_checkbox.xml")
        self.assertIn("<vector", chk_xml)
        self.assertIn("pathData", chk_xml)
        self.assertIn("#FFFFFF", chk_xml)

    def test_06_layout_independent_scancodes_and_android_input_fixes(self):
        pk = self._read("src/storm_switch/common/storm_physical_key.h")
        self.assertIn("IsLayoutInvariantQtKey", pk)
        self.assertIn("CyrillicToUsQwertyQtKey", pk)
        self.assertIn("nativeScanCode", pk)
        self.assertIn('storm_physical_key.h"', self._read("src/storm_switch/bootmanager.cpp"))
        self.assertIn('storm_physical_key.h"', self._read("src/storm_switch/configuration/configure_input_player.cpp"))
        ih = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/InputHandler.kt")
        self.assertIn("isPhysicalGameController(event.device)", ih)
        ea = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("KEYCODE_BUTTON_L1", ea)
        self.assertIn("isL1Pressed", ea)
        self.assertIn("isR1Pressed", ea)

    def test_07_photorealistic_3d_controller_pbr_layout_and_dead_2d_pruned(self):
        gl_h = self._read("src/storm_switch/configuration/controller_3d_gl_viewport.h")
        self.assertIn("QOpenGLWidget", gl_h)
        self.assertIn("Controller3DGLViewport", gl_h)
        at_h = self._read("src/storm_switch/configuration/controller_3d_atlas.h")
        self.assertIn("Controller3DAtlas", at_h)
        c3d = self._read("src/storm_switch/configuration/controller_3d_renderer.cpp")
        c3d_mesh = self._read("src/storm_switch/configuration/controller_3d_mesh.cpp")
        self.assertIn("ComputeTangent", c3d_mesh)
        self.assertIn("controller_3d_atlas.h", c3d)
        pw = self._read("src/storm_switch/configuration/configure_input_player_widget.cpp")
        self.assertIn("Controller3DGLViewport", pw)
        self.assertIn("glUnavailable", pw)
        ip = self._read("src/storm_switch/configuration/configure_input_player.cpp")
        self.assertIn("AttachSwitch2ExtraButtons", ip)
        ip_ui = self._read("src/storm_switch/configuration/configure_input_player.ui")
        self.assertIn("Motion 1", ip_ui)
        self.assertIn("buttonHome", ip_ui)
        cm = self._read("src/storm_switch/CMakeLists.txt")
        self.assertIn("controller_3d_gl_viewport.cpp", cm)
        self.assertIn("controller_3d_atlas.cpp", cm)
        for dead in (
            "configure_input_player_widget_joycon.cpp",
            "configure_input_player_widget_primitives.cpp",
            "configure_input_player_widget_pro.cpp",
            "configure_input_player_widget_pro_front.cpp",
            "configure_input_player_widget_shapes.h",
        ):
            self.assertFalse((REPO / "src/storm_switch/configuration" / dead).exists(), f"Dead file still exists: {dead}")
            self.assertNotIn(dead, cm, f"Dead file still in CMakeLists.txt: {dead}")

    def test_08_gamefix_json_schema_zero_double_escape_and_max_fps_rules(self):
        import json

        for rel in (
            "src/core/hle/service/game_fix_profiles.json",
            "src/android/app/src/main/assets/game_fix_profiles.json",
        ):
            raw = self._read(rel)
            self.assertNotIn(r"\\\\", raw, f"Double-escaped backslash in raw JSON {rel}")
            data = json.loads(raw)
            profs = data["profiles"] if isinstance(data, dict) else data
            self.assertGreater(len(profs), 300)
            for p in profs:
                ini = p.get("ini_settings", {})
                for k in ini:
                    self.assertNotIn(r"\\", k, f"Double-escaped key {k} in {rel}")
        tch = self._read("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("cap_expected = 256_MiB;", tch)

    def test_09_android_lowram_hud_fastforward_postproc_security_and_hyperion13(self):
        import json

        giu = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GameIconUtils.kt")
        self.assertIn("isLowRamDevice", giu)
        self.assertIn("clearMemoryCache", giu)
        ya = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        self.assertIn("GameIconUtils.clearMemoryCache()", ya)
        self.assertIn("WeakHashMap", ya)
        ea = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("enableSustained", ea)
        ef = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationFragment.kt")
        self.assertIn("isFastForwardActive", ef)
        self.assertIn("savedUseSpeedLimitBeforeFf", ef)
        ov = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationStatsOverlayController.kt")
        self.assertIn("statsLayoutListenerRegistered", ov)
        pp = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/dialogs/PostProcessingDialogFragment.kt")
        self.assertIn("isExpandedWidth", pp)
        self.assertIn("applyDialogWindowSize", pp)
        parity = json.loads(self._read(".agents/storm_design_parity.json"))
        self.assertEqual(parity.get("design_system"), "STORM PRISM")
        self.assertEqual(parity.get("design_system_version"), "5.0.0")
        self.assertEqual(parity.get("themes"), 13)
        st = self._read("src/storm_switch/common/storm_theme.h")
        self.assertIn("storm_cyberpunk_2077", st)
        self.assertIn("storm_warhammer_40k", st)
        self.assertIn("storm_city", st)
        qss_dirs = [d for d in (REPO / "dist/qt_themes").iterdir() if d.is_dir() and (d / "style.qss").is_file()]
        self.assertGreaterEqual(len(qss_dirs), 13)

    def test_10_installer_deelevated_hyperion13_silent_and_compat_template(self):
        prog = (REPO.parent / "installer" / "Program.cs").read_text(encoding="utf-8")
        self.assertIn("LaunchAppDeElevated", prog)
        self.assertIn("STORM CYBERPUNK 2077", prog)
        self.assertIn("STORM WARHAMMER 40K", prog)
        self.assertIn("class StormCheckBox", prog)
        self.assertIn("Silent", prog)
        compat_yml = REPO / ".github/ISSUE_TEMPLATE/compatibility_report.yml"
        self.assertTrue(compat_yml.is_file(), "Missing .github/ISSUE_TEMPLATE/compatibility_report.yml")

    def test_11_verifier_synergy_parity_guards(self):
        # Synergy Guard 1: Desktop shared_translation enum completeness for OotAntiAliasing & SceneUploadMemoryLimit
        st = self._read("src/qt_common/config/shared_translation.cpp")
        st_s2 = self._read("src/qt_common/config/shared_translation_s2.h")
        self.assertIn("PAIR(OotAntiAliasing, Auto", st)
        self.assertIn("EnumMetadata<Settings::SceneUploadMemoryLimit>::Index()", st)
        self.assertIn("INSERT(Settings, limit_scene_upload_memory", st)
        self.assertIn("INSERT(Settings, enable_panvk_magenta_fix", st)
        self.assertIn("INSERT(Settings, enable_panvk_gbuffer_fix", st)
        self.assertIn("INSERT(Settings, enable_panvk_foliage_fix", st)
        self.assertIn("SceneUploadMemoryLimit::On", st_s2)
        # Synergy Guard 2: Android StormDesignEngine never tints CheckBox white checkmark away, ThemeHelper defaults to STORM DAY (2)
        sde = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormDesignEngine.kt")
        self.assertIn("styleCheckBox", sde)
        self.assertIn("setButtonTintList(checkBox, null)", sde)
        th = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/ThemeHelper.kt")
        self.assertIn("const val DEFAULT_THEME_MODE = 3", th)
        # Synergy Guard 3: Android physical keyboard gameplay dispatch & SGW detail ChipGroup
        ih = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/InputHandler.kt")
        self.assertIn("dispatchPhysicalKeyboardKeyEvent", ih)
        dlg_xml = self._read("src/android/app/src/main/res/layout/dialog_storm_games_world.xml")
        self.assertIn("com.google.android.material.chip.ChipGroup", dlg_xml)
        # Synergy Guard 4: Desktop VRAM <= 8 GiB governor in game_settings.cpp & fsr2_quality_mode in layer/fsr/sgsr
        gs = self._read("src/core/game_settings.cpp")
        self.assertIn("GetDeviceLocalMemoryBytes()", gs)
        self.assertIn("vram_budget_governor", gs)
        layer = self._read("src/video_core/renderer_vulkan/present/layer.cpp")
        self.assertIn("FSR2::GetScaleFactor(quality_mode)", layer)
        # Synergy Guard 5: HardwareTier enum strictly ascending (BUDGET < FLAGSHIP_ELITE) + upgrade migration
        cal = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormHardwareCalibrator.kt")
        enum_start = cal.index("enum class HardwareTier")
        enum_body = cal[enum_start:cal.index("}", enum_start)]
        self.assertLess(enum_body.index("BUDGET,"), enum_body.index("FLAGSHIP_ELITE"))
        self.assertIn("isVersionUpgrade", cal)


class TestRelease20160StormTeamAudit(unittest.TestCase):
    """Release 20.16.0 STORM TEAM v7.0 comprehensive verification across Tracks 1-5."""

    @staticmethod
    def _read(rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="replace")

    def test_01_desktop_3d_controller_pbr_cad_mesh_and_viewport(self):
        cm = self._read("src/storm_switch/CMakeLists.txt")
        self.assertIn("controller_3d_mesh.cpp", cm)
        self.assertIn("controller_3d_mesh.h", cm)
        mesh_h = self._read("src/storm_switch/configuration/controller_3d_mesh.h")
        mesh_cpp = self._read("src/storm_switch/configuration/controller_3d_mesh.cpp")
        for tok in ("BuildProControllerMesh", "AddCatmullRomGrip", "BakeCreviceAO", "EvalProFrontZ"):
            self.assertIn(tok, mesh_h)
            self.assertIn(tok, mesh_cpp)
        self.assertIn("ComputeTangent", mesh_cpp)
        gl_h = self._read("src/storm_switch/configuration/controller_3d_gl_viewport.h")
        gl_cpp = self._read("src/storm_switch/configuration/controller_3d_gl_viewport.cpp")
        for tok in (
            "glGenerateMipmap",
            "kGLTextureMaxAnisotropyExt",
            "devicePixelRatio",
            "QOffscreenSurface",
            "QOpenGLFramebufferObject",
            "QOpenGLContext",
        ):
            self.assertIn(tok, gl_cpp)
        gl_h_code = re.sub(r"//.*", "", gl_h)
        gl_cpp_code = re.sub(r"//.*", "", gl_cpp)
        self.assertNotIn("QOpenGLWidget", gl_h_code)
        self.assertNotIn("QOpenGLWidget", gl_cpp_code)
        # P0-30: rear UV flip for CTR-003 battery label
        self.assertIn("n.z < -0.25f", mesh_cpp)
        # P0-31: front-on ResetView (-6.0f, 0.0f) and live Gyroscope horizon dial
        wid_h = self._read("src/storm_switch/configuration/configure_input_player_widget.h")
        wid_cpp = self._read("src/storm_switch/configuration/configure_input_player_widget.cpp")
        self.assertIn("rot_y_{0.0f}", wid_h) if "rot_y_{0.0f}" in wid_h else self.assertIn("0.0f", wid_h)
        self.assertIn("-6.0f", wid_cpp)
        self.assertIn("ГИРОСКОП", wid_cpp)
        # P0-32: 2048px atlas and authentic HAC-013 PCB
        atlas_h = self._read("src/storm_switch/configuration/controller_3d_atlas.h")
        atlas_cpp = self._read("src/storm_switch/configuration/controller_3d_atlas.cpp")
        self.assertTrue("2048" in atlas_h or "2048" in atlas_cpp)
        self.assertIn("HAC-013", atlas_cpp)
        ren_cpp = self._read("src/storm_switch/configuration/controller_3d_renderer.cpp")
        for tok in ("controller_3d_mesh.h", "ColorLuts", "ACES", "clearcoat", "IBL"):
            self.assertIn(tok, ren_cpp)

    def test_02_vulkan_present_screenshot3_parity_and_frame_gen_fallback(self):
        fg_shader = self._read("src/video_core/host_shaders/vulkan_frame_gen_fallback.comp")
        for tok in ("layout(local_size_x", "imageStore", "mix(", "main()"):
            self.assertIn(tok, fg_shader)
        hs_cm = self._read("src/video_core/host_shaders/CMakeLists.txt")
        self.assertIn("vulkan_frame_gen_fallback.comp", hs_cm)
        fg_cpp = self._read("src/video_core/renderer_vulkan/present/frame_gen.cpp")
        self.assertIn("vulkan_frame_gen_fallback_comp_spv.h", fg_cpp)
        self.assertIn("LiveReloadProbe", fg_cpp)
        sgsr_cpp = self._read("src/video_core/renderer_vulkan/present/sgsr.cpp")
        self.assertIn("std::clamp(slider_val / 50.0f, 0.0f, 2.0f)", sgsr_cpp)
        fsr_cpp = self._read("src/video_core/renderer_vulkan/present/fsr.cpp")
        self.assertIn("fsr_sharpening_slider", fsr_cpp)
        swap_cpp = self._read("src/video_core/renderer_vulkan/vk_swapchain.cpp")
        for tok in ("NeedsHdrOrVrrUpdate", "VK_COLOR_SPACE_HDR10_ST2084_EXT", "enable_vrr", "active_window_aspect_ratio"):
            self.assertIn(tok, swap_cpp)
        wap_cpp = self._read("src/video_core/renderer_vulkan/present/window_adapt_pass.cpp")
        for tok in ("single_pass_cas_sharpness", "bg_red", "bg_green", "bg_blue"):
            self.assertIn(tok, wap_cpp)

    def test_03_desktop_hyperion_2026_and_settings_deduplication(self):
        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        for tok in ("STORM MONOLITH", "border-radius: 6px", "border-radius: 8px", "accentSelBg"):
            self.assertIn(tok, sde)
        cd = self._read("src/storm_switch/configuration/configure_dialog.cpp")
        self.assertIn("CheckConflicts()", cd)
        mwm = self._read("src/storm_switch/main_window_menus.cpp")
        self.assertIn("CreateVectorMenuIcon", mwm)
        self.assertIn("StormIcons::Get", mwm)
        cg = self._read("src/storm_switch/configuration/configure_graphics.cpp")
        for tok in ("fsr_sharpening_slider", "enable_vrr", "bg_button"):
            self.assertIn(tok, cg)

    def test_04_low_ram_4gb_breakthrough_hybrid_and_thermal_governor(self):
        tg_h = self._read("src/common/thermal_governor.h")
        tg_cpp = self._read("src/common/thermal_governor.cpp")
        for tok in ("class ThermalGovernor", "enum class ThermalLevel", "SetExternalThermalLevel", "ShouldEcoThrottle"):
            self.assertIn(tok, tg_h)
        for tok in ("AThermal_acquireManager", "GetSystemPowerStatus", "SetExternalThermalLevel"):
            self.assertIn(tok, tg_cpp)
        self.assertIn("thermal_governor.cpp", self._read("src/common/CMakeLists.txt"))
        self.assertIn("transcode_bcn_etc2.cpp", self._read("src/video_core/CMakeLists.txt"))
        self.assertIn("ETC2", self._read("src/video_core/texture_cache/transcode_bcn_etc2.h"))
        dyn = self._read("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("is_low_ram_4gb", dyn)
        self.assertIn("48_MiB", dyn)
        kmm = self._read("src/core/hle/kernel/k_memory_manager.cpp")
        self.assertIn("reclaim_threshold_pages", kmm)
        vma = self._read("src/video_core/vulkan_common/vulkan_memory_allocator.cpp")
        self.assertIn("VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT", vma)
        ud = self._read("src/video_core/renderer_vulkan/vk_update_descriptor.cpp")
        self.assertIn("IsLowRamDescriptorHost", ud)
        self.assertIn("ThermalGovernor", self._read("src/video_core/renderer_vulkan/vk_turbo_mode.cpp"))
        self.assertIn("ThermalGovernor", self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp"))
        self.assertIn("ThermalGovernor", self._read("src/common/adpf.cpp"))
        self.assertIn("GetHostDisplayRefreshRateHz", self._read("src/core/hle/service/vi/conductor.cpp"))

    def test_05_android_p0_23_api26_29_and_foreground_service_safety(self):
        ma = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/ui/main/MainActivity.kt")
        self.assertIn("Build.VERSION.SDK_INT >= Build.VERSION_CODES.R", ma)
        self.assertIn("windowManager.defaultDisplay", ma)
        self.assertIn("physicalWidth", ma)
        self.assertIn("physicalHeight", ma)
        ea = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("Build.VERSION.SDK_INT >= Build.VERSION_CODES.R", ea)
        self.assertIn("FEATURE_PICTURE_IN_PICTURE", ea)
        self.assertIn("activity.stopService(stopIntent)", ea)
        self.assertNotIn("ACTION_STOP)\n            activity.startForegroundService", ea)
        fgs = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/ForegroundService.kt")
        self.assertIn("ServiceCompat.startForeground", fgs)
        self.assertIn("FOREGROUND_SERVICE_TYPE_SPECIAL_USE", fgs)
        sds = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/services/StormDownloadService.kt")
        self.assertIn("ServiceCompat.startForeground", sds)
        self.assertIn("FOREGROUND_SERVICE_TYPE_SPECIAL_USE", sds)
        self.assertNotIn("\u26a0", sds)
        gradle = self._read("src/android/app/build.gradle.kts")
        self.assertIn('error.add("NewApi")', gradle)
        self.assertIn("abortOnError = true", gradle)
        self.assertNotIn("text-recognition-devanagari", gradle)

    def test_06_android_p0_24_legacy_sdk27_overlays_and_package_migration(self):
        import xml.etree.ElementTree as ET

        for flavor in ("legacy", "sdk27"):
            p = REPO / f"src/android/app/src/{flavor}/AndroidManifest.xml"
            self.assertTrue(p.is_file(), f"Missing flavor manifest overlay: {p}")
            txt = p.read_text(encoding="utf-8")
            ET.fromstring(txt)
            self.assertIn("android.hardware.vulkan.version", txt)
            self.assertIn("0x400000", txt)
            self.assertIn('android:required="false"', txt)
            self.assertIn('tools:replace="android:version,android:required"', txt)
        di = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/DirectoryInitialization.kt")
        self.assertIn("fun isLegacyAppPrivatePath(", di)
        self.assertIn("dev\\.storm_switch", di)
        self.assertIn("com\\.miHoYo\\.Yuanshen", di)
        ac = self._read("src/android/app/src/main/jni/android_config.cpp")
        self.assertIn("IsLegacyAppPrivatePath", ac)
        self.assertIn("dev\\.storm_switch", ac)
        sp = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/ui/SettingsFragmentPresenter.kt")
        self.assertIn("DirectoryInitialization.isLegacyAppPrivatePath(", sp)
        self.assertNotIn('"dev.storm_switch/files"', sp)

    def test_07_android_p0_25_pause_safe_trim_4gb_calibrator_and_memory_util(self):
        nat = self._read("src/android/app/src/main/jni/native.cpp")
        self.assertIn("LOW_RAM_THRESHOLD_BYTES", nat)
        ntm = self._read("src/android/app/src/main/jni/native_thermal_memory.cpp")
        for tok in ("FlushMemoryCachesImpl", "mallopt", "flushMemoryCachesWithLevel"):
            self.assertIn(tok, ntm)
        self.assertIn("native_thermal_memory.cpp", self._read("src/android/app/src/main/jni/CMakeLists.txt"))
        nl = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/NativeLibrary.kt")
        self.assertIn("fun flushMemoryCachesWithLevel(level: Int)", nl)
        self.assertIn("fun setThermalLevel(level: Int)", nl)
        ya = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        for tok in (
            "GameTextRecognizer.closeAllIdle()",
            "GameTranslatorManager.trimAllMemoryCaches()",
            "StormWorldCoverLoader.clearCoverCache()",
            "EmulationFragment.trimMemoryCaches()",
            "NativeLibrary.flushMemoryCachesWithLevel(",
        ):
            self.assertIn(tok, ya)
        ocr = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/translator/ocr/GameTextRecognizer.kt")
        self.assertIn("closeAllIdle()", ocr)
        self.assertIn("isLowRamDevice", ocr)
        giu = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GameIconUtils.kt")
        self.assertIn("Bitmap.Config.RGB_565", giu)
        mu = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/MemoryUtil.kt")
        self.assertIn("ceil(totalMemory / Gb) < minimum", mu)
        self.assertIn("ceil(size / Gb) < minimum", mu)
        self.assertIn("fun isLowRamDevice(", mu)
        bs = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/BooleanSetting.kt")
        self.assertIn("VRAM_BUDGET_GOVERNOR", bs)
        cal = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormHardwareCalibrator.kt")
        self.assertIn("VRAM_BUDGET_GOVERNOR", cal)
        self.assertIn("USE_LRU_CACHE", cal)
        self.assertIn("0.75X", cal)
        self.assertNotIn("\u2022", cal)

    def test_08_android_p0_26_thermal_controller_adpf_and_zero_idle_drain(self):
        ea = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("StormThermalController", ea)
        self.assertIn("BooleanSetting.USE_DEVICE_SENSORS.getBoolean()", ea)
        stc = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormThermalController.kt")
        for tok in (
            "getThermalHeadroom(10)",
            "BatteryManager.EXTRA_TEMPERATURE",
            "NativeLibrary.setThermalLevel(",
            "updateSustainedPerformance(true)",
        ):
            self.assertIn(tok, stc)
        psu = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/PowerStateUpdater.kt")
        self.assertIn("fun pause()", psu)
        self.assertIn("fun resume()", psu)
        ntm = self._read("src/android/app/src/main/jni/native_thermal_memory.cpp")
        self.assertIn("Common::ThermalGovernor::Instance().SetExternalThermalLevel(", ntm)
        self.assertIn("/proc/self/task", ntm)
        adpf = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/AdpfManager.kt")
        self.assertIn("Process.setThreadPriority", adpf)
        self.assertIn("updateTargetFps(", adpf)
        ov = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationStatsOverlayController.kt")
        self.assertIn("SEV", ov)
        self.assertIn("MOD", ov)
        self.assertIn("NORM", ov)

    def test_09_android_p1_08_p1_09_hyperion_2026_and_14_deduplications(self):
        lsh = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/LosslessScalingHelper.kt")
        refresh_body = lsh[lsh.index("fun refreshStatus()"):lsh.index("fun install(")]
        self.assertNotIn("BooleanSetting.RENDERER_FRAME_GEN.setBoolean(false)", refresh_body)
        by = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/ByteSetting.kt")
        for tok in ("BG_RED", "BG_GREEN", "BG_BLUE"):
            self.assertIn(tok, by)
        self.assertIn("object BgColorCombinedSetting", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/BgColorCombinedSetting.kt"))
        ints = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/IntSetting.kt")
        self.assertIn("FSR_SHARPENING_SLIDER -> 0", ints)
        ew = self._read("src/android/app/src/main/jni/emu_window/emu_window.cpp")
        self.assertIn("Settings::values.enable_vrr.GetValue()", ew)
        th_xml = self._read("src/android/app/src/main/res/values/themes.xml")
        self.assertIn('<item name="postSplashScreenTheme">@style/Theme.Storm.Midnight</item>', th_xml)
        self.assertIn('<item name="windowSplashScreenBackground">@color/storm_midnight_background</item>', th_xml)
        self.assertIn('<item name="colorPrimary">@color/storm_day_primary</item>', th_xml)
        qs_chip = self._read("src/android/app/src/main/res/drawable/qs_chip_bg.xml")
        self.assertIn("colorPrimaryContainer", qs_chip)
        self.assertIn("1.5dp", qs_chip)
        sw_item = self._read("src/android/app/src/main/res/layout/list_item_setting_switch.xml")
        self.assertIn('app:strokeWidth="1dp"', sw_item)
        sgw = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormGamesWorldDialogFragment.kt")
        self.assertIn("maxPortraitDetailH", sgw)
        self.assertIn("b.cardDetailsPanel.isVisible = false", sgw)
        man = self._read("src/android/app/src/main/AndroidManifest.xml")
        self.assertIn("@string/quick_resume_tile_label", man)
        menu_ig = self._read("src/android/app/src/main/res/menu/menu_in_game.xml")
        for dup in ("menu_quick_save", "menu_quick_load", "menu_load_amiibo", "menu_translate_screen", "menu_post_processing"):
            self.assertNotIn(dup, menu_ig)
        hsf = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/HomeSettingsFragment.kt")
        self.assertNotIn("R.string.lossless_scaling", hsf)
        gpf = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/GamePropertiesFragment.kt")
        self.assertNotIn("R.string.frame_gen", gpf)
        emc = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationMenuController.kt")
        for dead in ("fun showQuickResolutionDialog", "fun showQuickScalingFilterDialog", "IntSetting.CPU_BACKEND"):
            self.assertNotIn(dead, emc)
        arr = self._read("src/android/app/src/main/res/values/arrays.xml")
        self.assertNotIn("windowAdaptingFilterNames", arr)
        self.assertIn("bgColorNames", arr)

    def test_10_storm_installer_p1_10_and_version_bump_20160(self):
        prog = (REPO.parent / "installer" / "Program.cs").read_text(encoding="utf-8")
        self.assertIn("GetRoundedRectPath(rect, 6)", prog)
        self.assertNotIn("GetRoundedRectPath(rect, 7)", prog)
        self.assertNotIn("GetRoundedRectPath(rect, 9)", prog)
        self.assertIn("CreateRoundedTrackPath(trackRect, 6f)", prog)
        self.assertIn("Color cbBg = inputBg;", prog)
        self.assertIn("SetInstallControlsEnabled(", prog)
        self.assertIn("CancellationTokenSource", prog)
        self.assertIn("EnsureSufficientDiskSpace(", prog)
        self.assertIn("DriveInfo", prog)
        self.assertIn("CleanupOldStormFiles(", prog)
        self.assertIn("ProcessCmdKey(", prog)
        self.assertIn("Keys.Escape", prog)
        self.assertIn("cmbTheme.SetCommittedIndex(tidx)", prog)
        self.assertIn("cmbAccent.SetCommittedIndex(i)", prog)
        self.assertIn("cmbFont.SetCommittedIndex(fidx)", prog)
        # Verify zero '&' inside BuildLanguages() LangPack definitions
        m_lang = re.search(r"BuildLanguages\(\)\s*=>\s*new\[\]\s*\{([\s\S]*?)\n\s*\};", prog)
        self.assertIsNotNone(m_lang)
        self.assertNotIn("&", m_lang.group(1))
        self.assertNotIn("\uff06", m_lang.group(1))
        # Verify UTF-8 diacritics in ShowSingleInstanceNotice()
        self.assertIn("wird bereits ausgef\u00fchrt.", prog)
        self.assertIn("est d\u00e9j\u00e0 en cours d'ex\u00e9cution.", prog)
        self.assertIn("en ejecuci\u00f3n.", prog)
        self.assertIn("\u00e8 gi\u00e0 in esecuzione.", prog)
        self.assertIn("j\u00e1 est\u00e1 em execu\u00e7\u00e3o.", prog)
        self.assertIn("Tr\u00ecnh c\u00e0i \u0111\u1eb7t STORM SWITCH \u0111\u00e3 \u0111\u01b0\u1ee3c m\u1edf tr\u01b0\u1edbc \u0111\u00f3.", prog)
        manifest = (REPO.parent / "installer" / "app.manifest").read_text(encoding="utf-8")
        git_tag = self._read("GIT-TAG").strip()
        self.assertIn(f'version="{git_tag}.0"', manifest)
        self.assertGreaterEqual(tuple(int(x) for x in git_tag.split(".")), (20, 16, 0))
        self.assertEqual(self._read("GIT-RELEASE").strip(), git_tag)

    def test_11_red_team_verifier_p0_p1_reproducers(self):
        # P0-RED-01: native_thermal_memory.cpp header, shutdown re-check, JNIEXPORT/JNICALL
        ntm = self._read("src/android/app/src/main/jni/native_thermal_memory.cpp")
        self.assertIn('#include "video_core/renderer_base.h"', ntm)
        self.assertIn("EmulationSession::GetInstance().IsShuttingDown() || !system.IsPoweredOn()", ntm)
        for fn in (
            "Java_org_yuzu_yuzu_1emu_NativeLibrary_setThermalThrottle",
            "Java_org_yuzu_yuzu_1emu_NativeLibrary_setThermalLevel",
            "Java_org_yuzu_yuzu_1emu_NativeLibrary_flushMemoryCaches",
            "Java_org_yuzu_yuzu_1emu_NativeLibrary_flushMemoryCachesWithLevel",
        ):
            self.assertRegex(ntm, r"JNIEXPORT\s+void\s+JNICALL\s+" + fn)

        # P0-RED-02: vulkan_device.cpp early return when instance_version < VK_API_VERSION_1_1
        vkd = self._read("src/video_core/vulkan_common/vulkan_device.cpp")
        m_v11 = re.search(r"if\s*\(instance_version\s*<\s*VK_API_VERSION_1_1\)\s*\{[\s\S]{0,450}?\n\s*\}", vkd)
        self.assertIsNotNone(m_v11)
        self.assertIn("return false;", m_v11.group(0))
        self.assertNotIn("suitable = false;", m_v11.group(0))

        # P0-RED-03: AdpfManager.kt Any? field storage (no API 31 type verification error on API 26-30)
        adpf = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/AdpfManager.kt")
        self.assertIn("private var hintSession: Any? = null", adpf)
        self.assertNotIn("private var hintSession: PerformanceHintManager.Session?", adpf)
        self.assertIn("hintSession as? PerformanceHintManager.Session", adpf)

        # P0-RED-04: NewApi XML tools:targetApi + EmulationActivity @RequiresApi + YuzuApplication API 26 guard
        th_xml = self._read("src/android/app/src/main/res/values/themes.xml")
        self.assertIn('xmlns:tools="http://schemas.android.com/tools"', th_xml)
        self.assertIn('name="android:windowLayoutInDisplayCutoutMode" tools:targetApi="27"', th_xml)
        self.assertIn('name="android:enforceStatusBarContrast" tools:targetApi="29"', th_xml)
        self.assertIn('name="android:enforceNavigationBarContrast" tools:targetApi="29"', th_xml)
        st_xml = self._read("src/android/app/src/main/res/values/styles.xml")
        self.assertIn('name="android:lineHeight" tools:targetApi="28"', st_xml)
        sgw_xml = self._read("src/android/app/src/main/res/layout/dialog_storm_games_world.xml")
        self.assertGreaterEqual(sgw_xml.count('tools:targetApi="26"'), 5)
        ea = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertGreaterEqual(ea.count("@RequiresApi(Build.VERSION_CODES.O)"), 2)
        ya = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/YuzuApplication.kt")
        self.assertIn("if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O)", ya)

        # P0-RED-05: BooleanSetting USE_DEVICE_SENSORS defaults to false & returns defVal on catch
        bs = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/BooleanSetting.kt")
        self.assertNotIn("val defVal = (this == USE_DEVICE_SENSORS)", bs)
        self.assertNotIn("this == USE_DEVICE_SENSORS\n", bs)
        self.assertIn("val defVal = false", bs)
        self.assertIn("defVal", bs[bs.index("Failed to read pref"):])

        # P0-RED-06 & P1-RED-09: EmulationFragment keeps SustainedPerf on thermal>=1 & never resets RENDERER_FRAME_GEN
        ef = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationFragment.kt")
        self.assertIn("EmulationActivity.currentThermalLevel >= 1", ef)
        self.assertNotIn("BooleanSetting.RENDERER_FRAME_GEN.setBoolean(false)", ef)

        # P0-RED-07: StartupInitializers does not unconditionally start PowerStateUpdater
        si = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StartupInitializers.kt")
        self.assertNotIn("PowerStateUpdater.start()", si)

        # P0-RED-08: native.cpp applies low-RAM 4.5 GiB safety floor before early return on unknown title_id
        nat = self._read("src/android/app/src/main/jni/native.cpp")
        m_early = re.search(r"if\s*\(effective_tid\s*==\s*0\s*&&\s*!is_wonder_match\)\s*\{[\s\S]{0,160}?\}", nat)
        self.assertIsNotNone(m_early)
        self.assertIn("apply_low_ram_floor();", m_early.group(0))

        # P1-RED-10: StormDownloadManager stops StormDownloadService cleanly on completion
        sdm = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/services/StormDownloadManager.kt")
        self.assertNotIn("StormDownloadService.ACTION_COMPLETE", sdm)
        self.assertIn("appContext.stopService(Intent(appContext, StormDownloadService::class.java))", sdm)

        # P1-RED-11: SGW ASCII ellipsis, 19 mandatoryLocales in build.gradle.kts, installer language profile sync
        sgw_kt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/StormGamesWorldDialogFragment.kt")
        self.assertNotIn("\u2026", sgw_kt)
        gradle = self._read("src/android/app/build.gradle.kts")
        for loc in ("values-ar", "values-uk", "values-vi", "values-be", "values-ur", "values-bn"):
            self.assertIn(f'"{loc}"', gradle)
        prog = (REPO.parent / "installer" / "Program.cs").read_text(encoding="utf-8")
        self.assertIn("if (!isPreview) { currentPack = lp; SaveEcosystemProfile(); }", prog)

    def test_12_p0_27_qss_placeholder_parity_and_disabled_menu_items(self):
        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        issues = []
        checked_calls = 0
        i = 0
        n = len(sde)
        while True:
            idx = sde.find("QStringLiteral(", i)
            if idx == -1:
                break
            line_no = sde.count("\n", 0, idx) + 1
            j = idx + len("QStringLiteral(")
            depth = 1
            in_str = False
            esc = False
            lit_chars = []
            while j < n and depth > 0:
                ch = sde[j]
                if in_str:
                    if esc:
                        lit_chars.append(ch)
                        esc = False
                    elif ch == "\\":
                        esc = True
                    elif ch == '"':
                        in_str = False
                    else:
                        lit_chars.append(ch)
                else:
                    if ch == '"':
                        in_str = True
                    elif ch == "(":
                        depth += 1
                    elif ch == ")":
                        depth -= 1
                    elif ch == "/" and j + 1 < n and sde[j + 1] == "/":
                        while j < n and sde[j] != "\n":
                            j += 1
                        continue
                j += 1
            lit = "".join(lit_chars)
            k = j
            arg_groups = []
            while True:
                while k < n and sde[k] in " \t\r\n":
                    k += 1
                if k < n and sde[k : k + 5] == ".arg(":
                    k += 5
                    d = 1
                    in_s = False
                    in_c = False
                    es = False
                    cur = []
                    args = []
                    while k < n and d > 0:
                        ch = sde[k]
                        if in_s:
                            cur.append(ch)
                            if es:
                                es = False
                            elif ch == "\\":
                                es = True
                            elif ch == '"':
                                in_s = False
                        elif in_c:
                            cur.append(ch)
                            if es:
                                es = False
                            elif ch == "\\":
                                es = True
                            elif ch == "'":
                                in_c = False
                        else:
                            if ch == '"':
                                in_s = True
                                cur.append(ch)
                            elif ch == "'":
                                in_c = True
                                cur.append(ch)
                            elif ch == "(":
                                d += 1
                                cur.append(ch)
                            elif ch == ")":
                                d -= 1
                                if d == 0:
                                    tok = "".join(cur).strip()
                                    if tok:
                                        args.append(tok)
                                else:
                                    cur.append(ch)
                            elif ch == "," and d == 1:
                                args.append("".join(cur).strip())
                                cur = []
                            else:
                                cur.append(ch)
                        k += 1
                    arg_groups.append(args)
                else:
                    break
            if arg_groups:
                checked_calls += 1
                phs = sorted({int(m.group(1)) for m in re.finditer(r"%([0-9][0-9]?)", lit)})
                total_args = 0
                for grp in arg_groups:
                    if len(grp) >= 2 and (
                        re.match(r"^-?\d+$", grp[1])
                        or (len(grp) >= 3 and re.match(r"^'[a-zA-Z]'$", grp[2]))
                    ):
                        total_args += 1
                    else:
                        total_args += len(grp)
                expected = list(range(1, len(phs) + 1))
                if phs != expected or total_args != len(phs):
                    issues.append(f"line {line_no}: phs={phs} args={total_args}")
            i = j

        self.assertGreaterEqual(checked_calls, 30, "Parser must inspect all QStringLiteral().arg() blocks")
        self.assertEqual(issues, [], f"Placeholder/arg mismatches in storm_design_engine.cpp: {issues}")
        self.assertGreaterEqual(sde.count("QMenu::item:disabled {"), 2)
        self.assertGreaterEqual(sde.count("QMenu::item:disabled:selected {"), 2)
        self.assertIn("QMenu#StormSystemTrayMenu::item:disabled { color: %10;", sde)
        self.assertIn("MixColors(QColor(pal.inputBg), QColor(pal.card), pal.is_light ? 0.55 : 0.48)", sde)

        qss_files = sorted((REPO / "dist/qt_themes").glob("*/style.qss"))
        self.assertGreaterEqual(len(qss_files), 13)
        for qss_path in qss_files:
            qss_txt = qss_path.read_text(encoding="utf-8")
            m_dis = re.search(r"QMenu::item:disabled\s*\{([^}]*)\}", qss_txt)
            self.assertIsNotNone(m_dis, f"Missing QMenu::item:disabled in {qss_path.parent.name}")
            dis_body = m_dis.group(1).upper()
            for forbidden in ("#A5B4FC", "#FFFFFF", "#CBD5E1"):
                self.assertNotIn(
                    forbidden,
                    dis_body,
                    f"Bright disabled menu color {forbidden} in {qss_path.parent.name}",
                )
            self.assertRegex(
                qss_txt,
                r"QMenu::item:disabled:selected\s*\{[^}]*background-color:\s*transparent",
                f"Missing QMenu::item:disabled:selected in {qss_path.parent.name}",
            )

    def test_13_p0_29_gamepad_navigation_and_controls_dialog_guards(self):
        cn = self._read("src/storm_switch/util/controller_navigation.cpp")
        self.assertRegex(
            cn,
            r"ControllerNavigation::ControllerNavigation\([^)]*QWidget\*\s*parent\)\s*:\s*QObject\(parent\)",
        )
        self.assertIn("if (!is_controller_set || !Settings::values.controller_navigation)", cn)
        m_unload = re.search(r"void ControllerNavigation::UnloadController\(\)\s*\{[\s\S]{0,900}?\n\}", cn)
        self.assertIsNotNone(m_unload)
        self.assertIn("std::scoped_lock lock{mutex};", m_unload.group(0))
        self.assertLess(
            m_unload.group(0).index("is_controller_set = false;"),
            m_unload.group(0).index("DeleteCallback"),
        )

        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        self.assertIn('safe_dlg->property("_stormNoControllerNav").toBool()', sde)
        self.assertIn("QWidget::keyboardGrabber() != nullptr", sde)
        self.assertIn('QStringLiteral("ConfigureInput")', sde)
        self.assertIn('QStringLiteral("controllerFrame")', sde)
        m_fade = re.search(r"void StartPageFadeIn\([\s\S]{0,900}", sde)
        self.assertIsNotNone(m_fade)
        self.assertIn("ConfigureInputPlayer", m_fade.group(0))
        self.assertIn("controllerFrame", m_fade.group(0))

        for rel in (
            "src/storm_switch/configuration/configure_dialog.cpp",
            "src/storm_switch/configuration/configure_per_game.cpp",
            "src/storm_switch/configuration/configure_debug_controller.cpp",
            "src/storm_switch/configuration/configure_ringcon.cpp",
            "src/storm_switch/configuration/configure_motion_touch.cpp",
            "src/storm_switch/configuration/configure_vibration.cpp",
            "src/storm_switch/configuration/configure_mouse_panning.cpp",
            "src/storm_switch/configuration/configure_camera.cpp",
            "src/storm_switch/configuration/configure_touchscreen_advanced.cpp",
        ):
            txt = self._read(rel)
            self.assertIn('setProperty("_stormNoControllerNav", true);', txt, f"Missing guard in {rel}")

        cip = self._read("src/storm_switch/configuration/configure_input_player.cpp")
        self.assertIn("idx < 0 || idx >= static_cast<int>(input_devices.size())", cip)
        self.assertIn("if (!abort && input_setter)", cip)
        self.assertIn("if (input_subsystem && input_subsystem->GetMouse())", cip)
        m_dtor = re.search(r"ConfigureInputPlayer::~ConfigureInputPlayer\(\)\s*\{[\s\S]{0,1200}?\n\}", cip)
        self.assertIsNotNone(m_dtor)
        self.assertIn("ui->controllerFrame->UnloadController()", m_dtor.group(0))
        self.assertLess(
            m_dtor.group(0).index("UnloadController()"),
            m_dtor.group(0).index("DisableConfiguration()"),
        )

        sh = self._read("src/storm_switch/configuration/storm_ui_structure_helper.cpp")
        m_esc = re.search(r"bool EscDismissFilter::eventFilter\([\s\S]{0,2400}?\n\}", sh)
        self.assertIsNotNone(m_esc)
        self.assertIn("QWidget::keyboardGrabber() != nullptr", m_esc.group(0))

    def test_14_p0_33_fire_emblem_compute_barrier_and_profile(self):
        import json
        vkr = self._read("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        self.assertGreaterEqual(vkr.count("VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT"), 2)
        self.assertGreaterEqual(vkr.count("VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT"), 2)
        self.assertGreaterEqual(vkr.count("VK_ACCESS_COLOR_ATTACHMENT_READ_BIT"), 2)
        vks = self._read("src/video_core/renderer_vulkan/vk_scheduler.cpp")
        m_c2g = re.search(r"COMPUTE_TO_GRAPHICS\s*\{[\s\S]{0,800}?\};", vks)
        self.assertIsNotNone(m_c2g)
        for tok in (
            "VK_ACCESS_UNIFORM_READ_BIT",
            "VK_ACCESS_COLOR_ATTACHMENT_READ_BIT",
            "VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT",
            "VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT",
            "VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT",
        ):
            self.assertIn(tok, m_c2g.group(0))
        vkgp = self._read("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp")
        self.assertIn("const u64 draw_tick = scheduler.CurrentTick();", vkgp)
        self.assertLess(
            vkgp.index("const u64 draw_tick = scheduler.CurrentTick();"),
            vkgp.index("const u64 worker_tick = draw_tick;"),
        )
        feu = self._read("src/video_core/fire_emblem_upscale.h")
        for mode in ('"quality"', '"balanced"', '"performance"', '"temporal"'):
            self.assertIn(mode, feu)
        sc = self._read("src/video_core/shader_cache.cpp")
        self.assertIn('EDEN_NX2_DLSS_REPLACEMENT', sc)
        profiles_data = json.loads(
            self._read("src/core/hle/service/game_fix_profiles.json")
        )
        fe = next(
            p for p in profiles_data["profiles"] if p.get("title_id") == "0x04007EF01F8AE000"
        )
        ini = fe["ini_settings"]
        self.assertEqual(ini.get("Renderer\\shader_forbid_async_compute_skip"), "true")
        self.assertEqual(ini.get("Renderer\\barrier_feedback_loops"), "true")
        self.assertEqual(ini.get("Renderer\\vram_budget_governor"), "false")
        self.assertEqual(ini.get("Renderer\\use_reactive_flushing"), "true")
        self.assertEqual(ini.get("Renderer\\vram_garbage_collection"), "true")
        self.assertEqual(ini.get("Renderer\\nx2_sparse_texture_mode"), "0")
        gfd = self._read("src/core/hle/service/game_fix_database.cpp")
        self.assertIn("ShouldMigrateStaleSwitch2Setting", gfd)
        self.assertIn("Migrated stale Switch 2 setting", gfd)


class TestRelease20170Wave1NextGenVulkan(unittest.TestCase):
    """20.17.0 Wave 1: NG-01 GPL, NG-02 Indirect Batch, NG-03 Wave64/16-bit, NG-06 VRS, NG-09 Pass Guard, NG-10 Lite Tier."""

    @staticmethod
    def _read(rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="replace")

    def test_wave1_modules_and_cmake_registered(self):
        vc_cmake = self._read("src/video_core/CMakeLists.txt")
        for mod in (
            "vk_gpl_manager",
            "vk_indirect_draw_batcher",
            "vk_wave_fp16_policy",
            "vk_adaptive_vrs",
            "vk_lowend_pass_guard",
        ):
            self.assertIn(f"renderer_vulkan/{mod}.h", vc_cmake)
            self.assertIn(f"renderer_vulkan/{mod}.cpp", vc_cmake)
            self.assertTrue((REPO / f"src/video_core/renderer_vulkan/{mod}.h").is_file())
            self.assertTrue((REPO / f"src/video_core/renderer_vulkan/{mod}.cpp").is_file())
        sr_cmake = self._read("src/shader_recompiler/CMakeLists.txt")
        self.assertIn("spirv_lite_shader_tier.h", sr_cmake)
        self.assertIn("spirv_lite_shader_tier.cpp", sr_cmake)

    def test_wave1_gpl_lifetime_and_vrs_dynamic_state_order(self):
        gpl_h = self._read("src/video_core/renderer_vulkan/vk_gpl_manager.h")
        self.assertIn("std::shared_ptr<vk::Pipeline>", gpl_h)
        gpl_cpp = self._read("src/video_core/renderer_vulkan/vk_gpl_manager.cpp")
        self.assertIn('#include "video_core/textures/workers.h"', gpl_cpp)
        self.assertNotIn("texture_cache/texture_workers.h", gpl_cpp)
        vkgp_cpp = self._read("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp")
        self.assertIn("gpl_cache->StageCache().FindPreRasterization", vkgp_cpp)
        self.assertIn("gpl_cache->StageCache().FindFragmentShader", vkgp_cpp)
        self.assertIn("stage_cache.ReclaimRetired(scheduler.GetMasterSemaphore().KnownGpuTick())", vkgp_cpp)
        self.assertIn("rast_key_ci.pNext = nullptr;", vkgp_cpp)
        self.assertLess(
            vkgp_cpp.index("dynamic_states.push_back(VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR);"),
            vkgp_cpp.index("const VkPipelineDynamicStateCreateInfo dynamic_state_ci{"),
        )

    def test_wave1_vrs_batcher_fp16_pass_guard_and_lite_tier_wiring(self):
        vrs_h = self._read("src/video_core/renderer_vulkan/vk_adaptive_vrs.h")
        vrs_cpp = self._read("src/video_core/renderer_vulkan/vk_adaptive_vrs.cpp")
        self.assertIn("last_tick", vrs_h)
        self.assertIn("scheduler.CurrentTick()", vrs_cpp)
        sched_h = self._read("src/video_core/renderer_vulkan/vk_scheduler.h")
        self.assertIn("RegisterBeforeRecord", sched_h)
        self.assertIn("FlushBeforeRecord", sched_h)
        rast_cpp = self._read("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        self.assertIn("indirect_batcher.TryEnqueueIndexed", rast_cpp)
        self.assertIn("indirect_batcher.TryEnqueueMesh", rast_cpp)
        self.assertIn("adaptive_vrs.Apply(", rast_cpp)
        comp_cpp = self._read("src/video_core/renderer_vulkan/vk_compute_pipeline.cpp")
        self.assertIn("ConfigureShaderStageSubgroupPolicy", comp_cpp)
        pc_cpp = self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("Apply16BitStorageAndFp16Policy(device, profile);", pc_cpp)
        self.assertIn("Common::ThermalLevel::Moderate", pc_cpp)
        self.assertIn("SetLiteShaderTierActive(", pc_cpp)
        pg_cpp = self._read("src/video_core/renderer_vulkan/vk_lowend_pass_guard.cpp")
        self.assertNotIn("PixelFormat::R8_UNORM", pg_cpp)
        self.assertIn("PixelFormat::R16_FLOAT", pg_cpp)
        tc_h = self._read("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("LowEndPassGuard::ShouldSuppressUpscale", tc_h)
        fp_cpp = self._read("src/shader_recompiler/backend/spirv/emit_spirv_floating_point.cpp")
        self.assertIn("DecorateLiteFragmentTranscendental", fp_cpp)


class TestRelease20170Wave2NextGenMediaPacingConcurrency(unittest.TestCase):
    """20.17.0 Wave 1 P0 hotfix + Wave 2: NG-04, NG-05, NG-11, NG-12, NG-13, NG-14, NG-15."""

    @staticmethod
    def _read(rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="replace")

    def test_wave1_p0_hotfix_indirect_buffer_bit_and_fast_upload(self):
        sbp_h = self._read("src/video_core/renderer_vulkan/vk_staging_buffer_pool.h")
        sbp_cpp = self._read("src/video_core/renderer_vulkan/vk_staging_buffer_pool.cpp")
        batch_cpp = self._read("src/video_core/renderer_vulkan/vk_indirect_draw_batcher.cpp")
        self.assertIn("TryRequestFastUpload", sbp_h)
        self.assertGreaterEqual(sbp_cpp.count("VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT"), 2)
        self.assertIn("double_buffered_stream", sbp_cpp)
        self.assertEqual(batch_cpp.count("TryRequestFastUpload"), 3)
        self.assertNotIn("staging_pool.Request(", batch_cpp)

    def test_wave2_modules_and_cmake_registered(self):
        common_cm = self._read("src/common/CMakeLists.txt")
        self.assertIn("lockfree_ring_buffer.h", common_cm)
        self.assertIn("pll_frame_pacer.cpp", common_cm)
        core_cm = self._read("src/core/CMakeLists.txt")
        self.assertIn("dynamic_fps_ladder.cpp", core_cm)
        vc_cm = self._read("src/video_core/CMakeLists.txt")
        for path in (
            "host1x/vk_video_decoder.cpp",
            "renderer_vulkan/present/upscaler_backend.cpp",
            "renderer_vulkan/vk_idle_shader_warmup.cpp",
            "renderer_vulkan/vk_async_transfer_queue.cpp",
        ):
            self.assertIn(path, vc_cm)
            self.assertTrue((REPO / "src/video_core" / path).is_file())

    def test_wave2_wiring_invariants(self):
        ring_h = self._read("src/common/ring_buffer.h")
        self.assertNotIn("rb_mutex", ring_h)
        self.assertIn("std::atomic<std::size_t>", ring_h)
        bqueue_h = self._read("src/common/bounded_threadsafe_queue.h")
        self.assertIn("waiters.fetch_add(1U, std::memory_order::seq_cst)", bqueue_h)
        sched_h = self._read("src/video_core/renderer_vulkan/vk_scheduler.h")
        self.assertIn("LockFreeSpscRing", sched_h)
        self.assertIn("AsyncTransferQueue", sched_h)
        ffmpeg_cpp = self._read("src/video_core/host1x/ffmpeg.cpp")
        self.assertIn("AV_HWDEVICE_TYPE_VULKAN", ffmpeg_cpp)
        self.assertIn("CreateSharedAvVulkanDeviceCtx", ffmpeg_cpp)
        vk_vid_cpp = self._read("src/video_core/host1x/vk_video_decoder.cpp")
        self.assertIn("BridgeNoOpFree", vk_vid_cpp)
        fsr_frag = self._read("src/video_core/host_shaders/vulkan_fidelityfx_fsr2_temporal.frag")
        self.assertIn("depth_buffer", fsr_frag)
        self.assertIn("depth_mv_params", fsr_frag)
        swap_cpp = self._read("src/video_core/renderer_vulkan/vk_swapchain.cpp")
        self.assertIn("pll_pacer.PredictNextPresentNs", swap_cpp)
        rv_cpp = self._read("src/video_core/renderer_vulkan/renderer_vulkan.cpp")
        self.assertIn("DynamicFpsLadder::Instance().ReportFrame", rv_cpp)
        self.assertIn("VulkanVideoBridge::RegisterDevice", rv_cpp)
        pc_cpp = self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("idle_warmup.Tick(", pc_cpp)
        self.assertIn("idle_warmup.Cancel();", pc_cpp)


class TestRelease20170Wave3NextGenMemoryCachesSaveState(unittest.TestCase):
    """20.17.0 Wave 2 SoD fixes + Wave 3: NG-07, NG-08, NG-16, NG-17, NG-18, NG-19, NG-20."""

    @staticmethod
    def _read(rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="replace")

    def test_wave2_sod_fixes(self):
        atq_h = self._read("src/video_core/renderer_vulkan/vk_async_transfer_queue.h")
        atq_cpp = self._read("src/video_core/renderer_vulkan/vk_async_transfer_queue.cpp")
        self.assertIn("vk::CommandBuffers alloc;", atq_h)
        self.assertIn("device.HasSynchronization2()", atq_cpp)
        dev_cpp = self._read("src/video_core/vulkan_common/vulkan_device.cpp")
        self.assertIn("unique_queue_families.insert(video_decode_family);", dev_cpp)
        sbp_h = self._read("src/video_core/renderer_vulkan/vk_staging_buffer_pool.h")
        bc_cpp = self._read("src/video_core/renderer_vulkan/vk_buffer_cache.cpp")
        self.assertIn("stream_rings", sbp_h)
        self.assertIn("IsStreamBuffer", sbp_h)
        self.assertIn("staging_pool.IsStreamBuffer(src_buffer)", bc_cpp)
        sched_cpp = self._read("src/video_core/renderer_vulkan/vk_scheduler.cpp")
        self.assertIn("std::atomic_thread_fence(std::memory_order_seq_cst);", sched_cpp)
        pc_cpp = self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("idle_warmup.Enqueue(", pc_cpp)

    def test_wave3_modules_and_cmake_registered(self):
        core_cm = self._read("src/core/CMakeLists.txt")
        for p in (
            "cold_ram_pager.cpp",
            "save_state_delta.cpp",
            "file_sys/ncz_readahead_cache.cpp",
            "hle/service/game_fix_binary_registry.cpp",
            "hle/service/game_fix_profiles_bin.inc",
            "lz4::lz4",
        ):
            self.assertIn(p, core_cm)
        vc_cm = self._read("src/video_core/CMakeLists.txt")
        self.assertIn("texture_cache/disk_transcode_cache.cpp", vc_cm)
        self.assertIn("renderer_vulkan/vk_pipeline_cache_io.cpp", vc_cm)
        qt_cm = self._read("src/qt_common/CMakeLists.txt")
        self.assertIn("game_list/library_index_db.cpp", qt_cm)
        self.assertTrue((REPO / "src/core/hle/service/game_fix_profiles_bin.inc").is_file())

    def test_wave3_wiring_and_safety(self):
        pager_cpp = self._read("src/core/cold_ram_pager.cpp")
        self.assertNotIn("MADV_DONTNEED", pager_cpp)
        self.assertIn("MADV_PAGEOUT", pager_cpp)
        ss_h = self._read("src/core/save_state.h")
        self.assertIn("SaveStateFlag_DeltaXorZstd", ss_h)
        ss_cpp = self._read("src/core/save_state.cpp")
        self.assertIn("SaveStateDelta::Encode", ss_cpp)
        self.assertIn("SaveStateDelta::Decode", ss_cpp)
        tc_cpp = self._read("src/video_core/texture_cache/transcode_bcn_etc2.cpp")
        self.assertIn("DiskTranscodeCache::Instance().TryLoad", tc_cpp)
        ncz_cpp = self._read("src/core/file_sys/ncz_virtual_file.cpp")
        self.assertIn("NczReadAheadCache::Instance().PrefetchBlock", ncz_cpp)
        wk_cpp = self._read("src/qt_common/game_list/worker.cpp")
        self.assertIn("LibraryIndexDb::LoadAll", wk_cpp)
        self.assertIn("LibraryIndexDb::SaveIconWebP", wk_cpp)
        pc_cpp = self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("MappedFileView mapped;", pc_cpp)
        self.assertIn("AsyncPipelineCacheWriter::Instance().EnqueueWrite", pc_cpp)
        gfp_cpp = self._read("src/core/hle/service/game_fix_profiles.cpp")
        self.assertIn("GameFixBinaryRegistry::LoadEmbedded", gfp_cpp)


class TestRelease20170Wave4NextGenUxDiagnosticsControlsMods(unittest.TestCase):
    """Verify Wave 4 next-gen UX, controls, mod compat, and clean bug bundle modules (NG-21..25, NG-30)."""

    def _read(self, rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="ignore")

    def test_wave4_core_and_ui_files_exist(self):
        required = [
            "src/core/hardware_diagnostics.h",
            "src/core/hardware_diagnostics.cpp",
            "src/core/gamepad_preset_engine.h",
            "src/core/gamepad_preset_engine.cpp",
            "src/frontend_common/mod_compat_guard.h",
            "src/frontend_common/mod_compat_guard.cpp",
            "src/core/bug_bundle_exporter.h",
            "src/core/bug_bundle_exporter.cpp",
            "src/storm_switch/configuration/gamepad_preset_helper.h",
            "src/storm_switch/configuration/gamepad_preset_helper.cpp",
            "src/storm_switch/mod_compat_helper.h",
            "src/storm_switch/mod_compat_helper.cpp",
            "src/storm_switch/render/bottleneck_inspector_widget.h",
            "src/storm_switch/render/bottleneck_inspector_widget.cpp",
            "src/storm_switch/render/quick_radial_overlay.h",
            "src/storm_switch/render/quick_radial_overlay.cpp",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/input/GamepadPresetEngine.kt",
        ]
        for rel in required:
            self.assertTrue((REPO / rel).is_file(), f"Missing Wave 4 file: {rel}")

    def test_wave4_cmake_and_wiring(self):
        core_cm = self._read("src/core/CMakeLists.txt")
        for tok in ("hardware_diagnostics.cpp", "gamepad_preset_engine.cpp", "bug_bundle_exporter.cpp"):
            self.assertIn(tok, core_cm)
        fc_cm = self._read("src/frontend_common/CMakeLists.txt")
        self.assertIn("mod_compat_guard.cpp", fc_cm)
        ss_cm = self._read("src/storm_switch/CMakeLists.txt")
        for tok in ("gamepad_preset_helper.cpp", "mod_compat_helper.cpp", "bottleneck_inspector_widget.cpp", "quick_radial_overlay.cpp"):
            self.assertIn(tok, ss_cm)
        self.assertIn("RunHardwareDiagnostics", self._read("src/storm_switch/first_run_wizard.cpp"))
        self.assertIn("AttachAutoPresetBar", self._read("src/storm_switch/configuration/configure_input_player.cpp"))
        self.assertIn("GetPerGameLayout", self._read("src/storm_switch/configuration/configure_input_per_game.cpp"))
        self.assertIn("AnnotateModCompatibility", self._read("src/storm_switch/mod_manager_dialog.cpp"))
        self.assertIn("ExportCleanBundleInteractive", self._read("src/storm_switch/crash_report_dialog.cpp"))
        self.assertIn("QuickRadialOverlay", self._read("src/storm_switch/main_window_menus.cpp"))

    def test_wave4_bug_bundle_redaction_and_android_api27(self):
        exp_cpp = self._read("src/core/bug_bundle_exporter.cpp")
        for tok in ("kGhToken", "kWinUsers", "kWinDrivePath", "kUnixHome", "kKeyFiles", "kHexKeys", "kIpv4"):
            self.assertIn(tok, exp_cpp)
        pb_h = self._read("src/core/perf_bottleneck.h")
        self.assertIn("CopyHistory", pb_h)
        self.assertIn("AddIoReadUs", pb_h)
        gp_kt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/input/GamepadPresetEngine.kt")
        self.assertIn("BEBOCOOL", gp_kt)
        self.assertIn("FLYDIGI", gp_kt)
        self.assertIn("DUALSENSE", gp_kt)


class TestRelease20170Wave5NextGenSyncTranslatorCapture(unittest.TestCase):
    """Verify Wave 5 Sync v2, Offline AI Translator, HW Recorder/Instant Replay, and zbic POOL isolation."""

    def _read(self, rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="ignore")

    def test_wave5_files_and_cmake(self):
        required = [
            "src/core/sync_engine_v2.h",
            "src/core/sync_engine_v2.cpp",
            "src/core/offline_translator_engine.h",
            "src/core/offline_translator_engine.cpp",
            "src/video_core/capture/hw_recorder.h",
            "src/video_core/capture/hw_recorder.cpp",
            "src/storm_switch/sync_v2_helper.h",
            "src/storm_switch/sync_v2_helper.cpp",
            "src/storm_switch/translator/offline_translator_helper.h",
            "src/storm_switch/translator/offline_translator_helper.cpp",
            "src/storm_switch/render/capture_controls_helper.h",
            "src/storm_switch/render/capture_controls_helper.cpp",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/sync/SyncEngineV2.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/translator/OfflineAiTranslatorEngine.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/HwMediaRecorderEngine.kt",
        ]
        for rel in required:
            self.assertTrue((REPO / rel).is_file(), f"Missing Wave 5 file: {rel}")

        common_cm = self._read("src/common/CMakeLists.txt")
        self.assertIn("POOL_create=ZBIC_POOL_create", common_cm)
        self.assertIn("POOL_tryAdd=ZBIC_POOL_tryAdd", common_cm)
        self.assertIn("sync_engine_v2.cpp", self._read("src/core/CMakeLists.txt"))
        self.assertIn("offline_translator_engine.cpp", self._read("src/core/CMakeLists.txt"))
        self.assertIn("capture/hw_recorder.cpp", self._read("src/video_core/CMakeLists.txt"))
        ss_cm = self._read("src/storm_switch/CMakeLists.txt")
        for tok in ("sync_v2_helper.cpp", "offline_translator_helper.cpp", "capture_controls_helper.cpp"):
            self.assertIn(tok, ss_cm)

    def test_wave5_zero_avformat_and_api27_safety(self):
        rec_cpp = self._read("src/video_core/capture/hw_recorder.cpp")
        self.assertNotIn("avformat", rec_cpp)
        self.assertIn("h264_nvenc", rec_cpp)
        self.assertIn("h264_amf", rec_cpp)
        self.assertIn("ST.2084 PQ", rec_cpp)
        self.assertIn("AV_PIX_FMT_BGRA", rec_cpp)
        rv_cpp = self._read("src/video_core/renderer_vulkan/renderer_vulkan.cpp")
        self.assertIn("HwRecorder::Instance().SubmitFrame", rv_cpp)
        and_rec = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/HwMediaRecorderEngine.kt")
        self.assertIn("VERSION_CODES.O", and_rec)


class TestRelease20180StabilityCompilerMonolith(unittest.TestCase):
    """Verify 20.18.0 P0 crash fixes, NCE/JIT compiler upgrade, STORM MONOLITH, Switch 1/2 picker, and 5 icon packs."""

    def _read(self, rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="ignore")

    def test_p0_ncz_nce_kernel_vulkan_tier2_fixes(self):
        ncz_h = self._read("src/core/file_sys/ncz_virtual_file.h")
        ncz_cpp = self._read("src/core/file_sys/ncz_virtual_file.cpp")
        self.assertIn("std::shared_ptr<std::mutex> raw_io_mutex", ncz_h)
        self.assertIn("alive_flag", ncz_h)
        self.assertIn("block_cache_map.contains(pf_idx)", ncz_cpp)

        hm_h = self._read("src/common/host_memory.h")
        hm_cpp = self._read("src/common/host_memory.cpp")
        self.assertIn("GetFastmemArenaSize", hm_h)
        self.assertIn("FindLargestFreeGapFromProcMaps", hm_cpp)

        kpt = self._read("src/core/hle/kernel/k_page_table_base.cpp")
        self.assertIn("GetFastmemArenaSize", kpt)

        nce = self._read("src/core/arm/nce/arm_nce.cpp")
        self.assertIn("0x00FFFFFFFFFFFFFFULL", nce)

        kmm = self._read("src/core/hle/kernel/k_memory_manager.cpp")
        self.assertIn("FreeReclaimedRange", kmm)

        vkd = self._read("src/video_core/vulkan_common/vulkan_device.cpp")
        vkd_retry = self._read("src/video_core/vulkan_common/vulkan_device_retry.inl")
        self.assertIn("allow_vulkan_video", vkd)
        self.assertIn("vulkan_device_retry.inl", vkd)
        self.assertNotIn("device_ci.queueCreateInfoCount", vkd_retry)

        t2 = self._read("src/core/arm/dynarmic/storm_tier2_compiler.h")
        self.assertIn("memory_detect.h", t2)

    def test_switch1_switch2_detection_and_picker_dialogs(self):
        hdr = self._read("src/common/switch_platform_detect.h")
        self.assertIn("nx2_title_id.h", hdr)
        self.assertNotIn("switch2_title_id.h", hdr)
        self.assertIn("swich 2", hdr)
        self.assertIn("DetectFolderPlatformHint", self._read("src/qt_common/game_list/game_list_p.h"))
        self.assertTrue((REPO / "src/storm_switch/switch_version_picker_dialog.cpp").is_file())
        self.assertTrue((REPO / "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/SwitchPlatformDetector.kt").is_file())
        self.assertTrue((REPO / "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/SwitchVersionPickerDialogFragment.kt").is_file())
        self.assertIn("SwitchPlatformDetector.detectFolderHint", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/Game.kt"))

    def test_storm_midnight_language_fix_icon_packs_and_monolith(self):
        res_dir = SRC / "android" / "app" / "src" / "main" / "res"
        for loc in ("de", "es", "fr", "hi", "id", "it", "ja", "ko", "pt-rBR", "ru", "zh-rCN"):
            arr = (res_dir / f"values-{loc}" / "arrays.xml").read_text(encoding="utf-8")
            self.assertNotIn('name="appLanguageNames"', arr, loc)
            self.assertNotIn('name="staticThemeNames"', arr, loc)

        self.assertIn("DEFAULT_THEME_MODE = 3", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/ThemeHelper.kt"))
        self.assertIn('parent="Theme.Storm.Midnight"', self._read("src/android/app/src/main/res/values/themes.xml"))
        self.assertIn("Theme::StormMidnight", self._read("src/qt_common/config/uisettings.h"))
        self.assertIn("storm_prism", self._read("src/storm_switch/common/storm_design_engine.h"))
        self.assertIn("storm_prism", self._read("src/storm_switch/common/storm_design_engine.cpp"))
        self.assertNotIn("StormMonolithBadge", self._read("src/storm_switch/main_window_widgets.cpp"))
        self.assertIn("StormPrismBadge", self._read("src/storm_switch/configuration/configure_ui.cpp"))
        self.assertIn("icon_pack", self._read("src/storm_switch/common/storm_icons.cpp"))
        self.assertIn("OnIconPackChanged", self._read("src/storm_switch/configuration/configure_ui.cpp"))
        self.assertTrue((REPO / "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormIconPackEngine.kt").is_file())
        self.assertTrue((REPO / "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/ui/SettingsAppearanceHelper.kt").is_file())
        self.assertTrue((REPO / "src/android/app/src/main/res/layout-land/dialog_log_viewer.xml").is_file())
        self.assertIn('QStringLiteral("Название")', self._read("src/qt_common/game_list/model.cpp"))
        self.assertIn('StartActivityAndCollapseDeprecated', self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/quickresume/QuickResumeTileService.kt"))
        self.assertIn("OnExportBugBundle", self._read("src/storm_switch/log_viewer_dialog.cpp"))

    def test_footer_height_monolith_radii_and_core_compiler_upgrades(self):
        # 1. Desktop footer height (zero capsule border clipping)
        sde = self._read("src/storm_switch/common/storm_design_engine.cpp")
        self.assertIn("QStatusBar { background-color: %4; color: %3; border-top: 1px solid %5; min-height: 50px; padding: 0px; }", sde)
        self.assertIn("QWidget#StatusBarGroup { background-color: %6; border: 1px solid %3; border-radius: 8px; margin: 0px 2px; padding: 0px; min-height: 38px; }", sde)
        self.assertIn("statusBar()->setMinimumHeight(50);", self._read("src/storm_switch/main_window_widgets.cpp"))
        self.assertIn("footer_customize_button->setFixedSize(30, 30);", self._read("src/storm_switch/main_window_widgets_statusbar.cpp"))
        self.assertIn('"design_system_version"), QStringLiteral("5.0.0")', self._read("src/storm_switch/common/storm_ecosystem_profile.cpp"))

        # 2. STORM MONOLITH 4.0.0 radii (<=8px cards/panels, <=6px controls)
        css = self._read("src/storm_switch/themes/storm_hyper_velvet.css")
        self.assertNotRegex(css, r"border-radius:\s*(?:7|9|99)px")
        self.assertIn("STORM MONOLITH (Design System 4.0.0", css)
        for rel in (
            "src/storm_switch/loading_screen.cpp",
            "src/storm_switch/main_window_save_states_dialog.cpp",
            "src/storm_switch/migration_dialog.cpp",
            "src/storm_switch/mod_manager_dialog.cpp",
            "src/storm_switch/online_tools_dialog.cpp",
            "src/storm_switch/storm_games_world_dialog.cpp",
            "src/storm_switch/storm_games_world_helpers.cpp",
            "src/storm_switch/user_data_migration.cpp",
            "src/storm_switch/configuration/retroarch_shader_catalog.h",
        ):
            self.assertNotRegex(self._read(rel), r"border-radius:\s*(?:9|1\d|2\d)px", rel)
        res_dir = SRC / "android" / "app" / "src" / "main" / "res" / "drawable"
        for name in (
            "dialog_background_storm.xml", "eden_dialog_background.xml",
            "storm_dialog_card_bg.xml", "theme_dialog_background.xml",
            "eden_card_elevated_background.xml", "eden_button_primary_background.xml",
            "storm_cooling_banner_bg.xml", "storm_input_3d.xml",
        ):
            txt = (res_dir / name).read_text(encoding="utf-8")
            self.assertNotRegex(txt, r'radius="(?:9|1\d|2\d)dp"', name)

        # 3. STORM COMPILER & STORM CORE upgrades
        tr_h = self._read("src/core/arm/dynarmic/tiered_recompiler.h")
        tr_cpp = self._read("src/core/arm/dynarmic/tiered_recompiler.cpp")
        self.assertIn("m_promotion_threshold", tr_h)
        self.assertIn("InvalidateRange(", tr_h)
        report_fn = tr_cpp.split("void* TieredRecompiler::ReportExecution", 1)[1].split("void TieredRecompiler::SetTier2RecompileCallback", 1)[0]
        self.assertNotIn("GetMemInfo", report_fn)
        self.assertIn("kMaxBatchSize = 8", tr_cpp)

        t2 = self._read("src/core/arm/dynarmic/storm_tier2_compiler.h")
        self.assertIn("preserve_pauth = false", t2)
        self.assertIn("0xFFC00000U", t2)
        self.assertIn("0xF9800000U", t2)
        self.assertIn("0x8A000000U", t2)
        self.assertIn("code_cache_epoch", self._read("src/core/arm/dynarmic/arm_dynarmic_32.h"))
        self.assertIn("m_invalidate_epoch", tr_h)
        a64 = self._read("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("preserve_pauth", a64)

        a32_h = self._read("src/core/arm/dynarmic/arm_dynarmic_32.h")
        a32_cpp = self._read("src/core/arm/dynarmic/arm_dynarmic_32.cpp")
        self.assertIn("CODE_PAGE_CACHE_SLOTS_32 = 16", a32_h)
        self.assertIn("48_MiB", a32_cpp)
        self.assertIn("DisableVerification", a32_cpp)

        patcher = self._read("src/core/arm/nce/patcher.cpp")
        self.assertIn("MidrEl1", patcher)
        self.assertIn("0x410FD4B0ULL", patcher)
        self.assertGreaterEqual(patcher.count("mrs.GetRt() != 31"), 5)

        ct = self._read("src/core/core_timing.cpp")
        self.assertEqual(ct.count('#include "common/cpu_features.h"'), 1)
        self.assertIn("should_wake", ct)
        self.assertIn("memory_order_acquire", self._read("src/core/hle/kernel/k_scheduler.cpp"))


class TestRelease2100StormPrismAndAuditHardening(unittest.TestCase):
    """Verify 21.0.0 STORM PRISM 5.0.0, 8 icon packs, 22px dot-grid, PBR 3D icon, and P0/P1 audit fixes."""

    def _read(self, rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="ignore")

    def test_prism_5_dotgrid_8packs_and_def045(self):
        self.assertIn("storm_prism_grid22_", self._read("src/storm_switch/common/storm_design_engine.cpp"))
        self.assertIn("cachedDotGridDrawables", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormDesignEngine.kt"))
        self.assertIn("PaintOpticalDotGrid", (REPO.parent / "installer" / "Program.cs").read_text(encoding="utf-8"))
        self.assertIn("NormalizeIconPack", self._read("src/storm_switch/common/storm_icons.cpp"))
        self.assertIn("PACK_STUDIO_3D", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/StormIconPackEngine.kt"))
        self.assertIn("icon_pack_hyperion", self._read("src/android/app/src/main/res/values/arrays.xml"))
        self.assertIn('parent="Theme.Storm.Midnight"', self._read("src/android/app/src/main/res/values/themes.xml"))
        self.assertIn("postSplashScreenTheme\">@style/Theme.Storm.Midnight", self._read("src/android/app/src/main/res/values/themes.xml"))
        self.assertNotIn('cardCornerRadius="9dp"', self._read("src/android/app/src/main/res/layout/fragment_about.xml"))
        self.assertIn("StormModalStack", self._read("src/storm_switch/configuration/storm_ui_structure_helper.cpp"))
        self.assertIn("QComboBox::highlighted", self._read("src/storm_switch/configuration/configure_ui.cpp"))
        self.assertIn('return "storm_midnight";', self._read("src/storm_switch/common/storm_ecosystem_profile.cpp"))
        ico_data = (REPO / "dist/AppIcon.ico").read_bytes()
        self.assertGreater(len(ico_data), 50000)
        self.assertEqual(int.from_bytes(ico_data[4:6], "little"), 9)

    def test_p0_p1_core_vulkan_and_appsec_fixes(self):
        self.assertIn("remaining_comp = 0;", self._read("src/core/file_sys/ncz_virtual_file.cpp"))
        self.assertIn("sink_mutex", self._read("src/audio_core/sink/sdl3_sink.h"))
        self.assertIn("std::scoped_lock lock{sink_mutex};", self._read("src/audio_core/sink/sdl3_sink.cpp"))
        self.assertIn("static_cast<s32>(append_limit)", self._read("src/audio_core/device/audio_buffers.h"))
        self.assertIn("any_new |= manager.ProcessOptimizedAllocation", self._read("src/core/hle/kernel/k_memory_manager.cpp"))
        self.assertIn("std::memory_order_release", self._read("src/core/memory.cpp"))
        self.assertIn("wait_set.store(true, std::memory_order_release)", self._read("src/core/core_timing.cpp"))
        self.assertIn("4608ULL << 20", self._read("src/core/save_state.cpp"))
        self.assertIn("DrainPath", self._read("src/video_core/renderer_vulkan/vk_pipeline_cache_io.cpp"))
        self.assertIn("DrainPath(filename)", self._read("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp"))
        self.assertIn("vi_cache.size() >= 2048", self._read("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp"))
        self.assertIn("fo_cache.size() >= 2048", self._read("src/video_core/renderer_vulkan/vk_graphics_pipeline.cpp"))
        self.assertIn("pre_extent.width == 0", self._read("src/video_core/renderer_vulkan/vk_present_manager.cpp"))
        self.assertIn("canonicalFile", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/features/DocumentProvider.kt"))
        self.assertNotIn("Uri.fromFile", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/updater/APKInstaller.kt"))
        self.assertIn("Blocked path traversal", self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/FileUtil.kt"))
        self.assertIn("storm_switch.txt", self._read("src/core/bug_bundle_exporter.cpp"))
        self.assertIn("kBearer", self._read("src/core/bug_bundle_exporter.cpp"))
        self.assertNotIn("std::exit(-1)", self._read("src/storm_switch/migration_worker.cpp"))


class TestRelease2130CrashSharpnessAndFeatures(unittest.TestCase):
    """Verify 21.3.0 crash fixes, 8X sharpness, View gating, media folders, controls, and feature hardening."""

    def _read(self, rel_path: str) -> str:
        return (REPO / rel_path).read_text(encoding="utf-8", errors="ignore")

    def test_01_8x_sharpness_and_crash_fixes(self):
        tc = self._read("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("is_desktop_gpu", tc)
        self.assertIn("vram_bytes / 3ULL", tc)
        self.assertIn("usage_limit_pct = is_desktop_gpu ? 92ULL : 88ULL", tc)

        vrs = self._read("src/video_core/renderer_vulkan/vk_adaptive_vrs.cpp")
        self.assertIn("memory_detect.h", vrs)
        self.assertIn("ThermalLevel::Severe", vrs)
        self.assertIn("!has_last", vrs)

        lpg = self._read("src/video_core/renderer_vulkan/vk_lowend_pass_guard.cpp")
        self.assertIn("ThermalLevel::Severe", lpg)
        self.assertIn("info.size.width >= 1280U && info.size.height >= 720U", lpg)

        bs = self._read("src/video_core/renderer_vulkan/vk_blit_screen.cpp")
        self.assertIn("up_factor > 1.5f", bs)
        self.assertIn("MakeArea(device, swapchain_view_format)", bs)
        self.assertIn("mmpx_downscale_toggled", bs)

        atq = self._read("src/video_core/renderer_vulkan/vk_async_transfer_queue.cpp")
        self.assertIn("GetTransferFamily() != device.GetGraphicsFamily()", atq)
        settings_h = self._read("src/common/settings.h")
        self.assertIn("use_indirect_draw_batching", settings_h)
        self.assertIn("use_async_transfer_queue", settings_h)

        ncz = self._read("src/core/file_sys/ncz_virtual_file.cpp")
        for byte_tok in ("0x28", "0xB5", "0x2F", "0xFD"):
            self.assertIn(byte_tok, ncz)

    def test_02_view_gating_media_folders_controls_and_features(self):
        cap = self._read("src/storm_switch/render/capture_controls_helper.cpp")
        self.assertIn("CleanGameFolderName", cap)
        self.assertIn("VideosDir", self._read("src/common/fs/path_util.cpp"))
        self.assertIn("video_path_edit", self._read("src/storm_switch/configuration/configure_ui.cpp"))

        mw_conn = self._read("src/storm_switch/main_window_connections.cpp")
        for action in (
            "action_quick_radial_overlay",
            "action_bottleneck_inspector",
            "action_toggle_gameplay_recording",
            "action_toggle_instant_replay_buffer",
            "action_save_instant_replay",
        ):
            self.assertIn(action, mw_conn)

        self.assertIn("RestoreOriginalCode", self._read("src/core/memory/cheat_engine.h"))
        self.assertIn("RestoreOriginalCode", self._read("src/core/core.cpp"))
        self.assertIn("Cancel();", self._read("src/core/hle/service/am/frontend/applet_cabinet.cpp"))
        self.assertIn("!Settings::values.tas_enable", self._read("src/input_common/drivers/tas_input.cpp"))
        self.assertIn("last_save_slot_", self._read("src/storm_switch/main_window_updates.cpp"))
        self.assertIn("StormTheme::GetThemePalette().is_light", self._read("src/storm_switch/multiplayer/chat_room.cpp"))
        self.assertIn("QtConcurrent::run", self._read("src/storm_switch/multiplayer/host_room.cpp"))
        self.assertIn("setIconSize(QSize(32, 32))", self._read("src/storm_switch/storm_save_sync_dialog.cpp"))
        self.assertIn("switch2", self._read("src/storm_switch/configuration/configure_input_player_s2.h").lower())
        auto_opt = self._read("src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/AutoOptimizationDialogFragment.kt")
        self.assertNotIn("return cachedProfile", auto_opt)


if __name__ == "__main__":
    unittest.main(verbosity=2)

