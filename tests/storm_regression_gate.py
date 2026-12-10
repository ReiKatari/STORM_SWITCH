# -*- coding: utf-8 -*-
"""
STORM SWITCH 18.8.1 - Permanent In-Repo Regression Gate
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
        pos_worker = tcb.find("Common::ThreadWorker texture_decode_worker")
        self.assertNotEqual(pos_async, -1)
        self.assertNotEqual(pos_worker, -1)
        self.assertLess(pos_async, pos_worker, "async_decodes must precede texture_decode_worker")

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
        self.assertIn("copy.buffer_row_length * block_size / BLOCK_SIZE", txt)
        self.assertNotIn("copy.buffer_row_length * block_size / block_width", txt)

    def test_08_xenoblade_gamefix_unique_tids(self):
        tids = ["0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000"]
        cpp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        kt = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/GameFixDatabase.kt")
        for tid in tids:
            c_cnt = len(re.findall(rf"0x{tid}ULL", cpp, re.IGNORECASE))
            k_cnt = len(re.findall(rf"0x{tid}L", kt, re.IGNORECASE))
            self.assertEqual(c_cnt, 1, f"game_fix_profiles.cpp expected 1 profile for {tid}, got {c_cnt}")
            self.assertEqual(k_cnt, 1, f"GameFixDatabase.kt expected 1 profile for {tid}, got {k_cnt}")

    def test_09_ninja_utf8_msvc_deps_prefix(self):
        rules = REPO / "build_ninja/CMakeFiles/rules.ninja"
        if not rules.exists():
            self.skipTest("build_ninja not generated")
        raw = rules.read_bytes()
        expected = b"msvc_deps_prefix = " + "Примечание: включение файла: ".encode("utf-8")
        self.assertIn(expected, raw)

    def test_10_xenoblade_buffer_reorder_disabled(self):
        txt = read_src("src/video_core/renderer_vulkan/vk_buffer_cache.cpp")
        m_fn = re.search(r"bool IsXenobladeProgram\(\)\s*noexcept\s*\{[\s\S]{0,600}?\}", txt)
        self.assertIsNotNone(m_fn, "IsXenobladeProgram helper missing in vk_buffer_cache.cpp")
        body = m_fn.group(0)
        for tid in ["0x0100FF500E34A000ULL", "0x0100E95004038000ULL", "0x010074F013262000ULL", "0x0100453019AA8000ULL"]:
            self.assertIn(tid, body, f"Missing {tid} in IsXenobladeProgram()")
        m_tu = re.search(r"track_usage\{[^}]*\}", txt)
        self.assertIsNotNone(m_tu)
        self.assertIn("IsXenobladeProgram()", m_tu.group(0))
        m_cr = re.search(r"BufferCacheRuntime::CanReorderUpload\([\s\S]{0,400}?return false;", txt)
        self.assertIsNotNone(m_cr)
        self.assertIn("IsXenobladeProgram()", m_cr.group(0))

    def test_11_vk_pipeline_cache_version_preserved(self):
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m = re.search(r"constexpr\s+u32\s+CACHE_VERSION\s*=\s*(\d+);", pc)
        self.assertIsNotNone(m, "CACHE_VERSION not found in vk_pipeline_cache.cpp")
        self.assertEqual(int(m.group(1)), 40)

    def test_12_xenoblade_gamefix_disable_buffer_reorder(self):
        tids = ["0100FF500E34A000", "0100E95004038000", "010074F013262000", "0100453019AA8000"]
        cpp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        kt = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/GameFixDatabase.kt")
        for tid in tids:
            m_c = re.search(rf"0x{tid}ULL[\s\S]{{0,2400}}?\n\s*\}}", cpp, re.IGNORECASE)
            self.assertIsNotNone(m_c, f"Missing C++ block for {tid}")
            self.assertIn(r'{"Renderer\\disable_buffer_reorder", "true"}', m_c.group(0))
            m_k = re.search(rf"0x{tid}L[\s\S]{{0,2400}}?\n\s*\)\s*\n\s*\),", kt, re.IGNORECASE)
            self.assertIsNotNone(m_k, f"Missing Kotlin block for {tid}")
            self.assertIn(r'"Renderer\\disable_buffer_reorder" to "true"', m_k.group(0))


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
        self.assertIn("ExportNxspackRequested", read_src("src/storm_switch/main_window.cpp"))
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
        self.assertIn("Settings::values.nx2_frames_ahead", read_src("src/core/hle/service/nx2_gsv.h"))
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
        mw = read_src("src/storm_switch/main_window.cpp")
        self.assertIn('SetKey("L+R+Plus")', mw)
        self.assertIn('SetKey("L+R+Right_Stick")', mw)
        po = read_src("src/storm_switch/render/performance_overlay.cpp")
        self.assertIn("m_btn_sidebar_gpu_acc", po)
        self.assertIn("Точность GPU: Обычная", po)
        self.assertNotIn("Обычн.", po)
        self.assertNotIn("Экстр.", po)
        ea = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt")
        self.assertIn("isL1Pressed && isR1Pressed", ea)
        self.assertIn("launchWithBananaNative", ea)
        sdl = read_src("src/input_common/drivers/sdl_driver.cpp")
        self.assertIn("HasXInput360UsbDevice", sdl)
        self.assertIn("SDL_RumbleGamepadTriggers", sdl)
        self.assertIn("RequestsJoyDual2", read_src("src/hid_core/hid_types.h"))
        self.assertIn("smoothed_mouse_stick", read_src("src/input_common/drivers/mouse.cpp"))
        self.assertIn("Settings::IsDockedMode()", read_src("src/video_core/renderer_vulkan/vk_swapchain.cpp"))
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
        self.assertIn("0xF7", try_body)
        self.assertIn("PixelFormat::R8_UNORM", try_body)
        self.assertIn("0x47", try_body)
        self.assertIn("PixelFormat::B8G8R8A8_UNORM", try_body)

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
        self.assertIn("temporal_con.jitter_params = {0.0f, 0.0f, 0.0f, variance_gamma};", fsr2)
        self.assertIn("VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL", fsr2)
        m_rp = re.search(r"CreateRenderPasses\([\s\S]{0,3000}", fsr2)
        self.assertIsNotNone(m_rp)
        self.assertIn("VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL", m_rp.group(0))
        m_hist = re.search(r"Synchronize newly written history[\s\S]{0,350}", fsr2)
        self.assertIsNotNone(m_hist)
        self.assertEqual(m_hist.group(0).count("VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL"), 2)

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
        m_qad = re.search(r"void\s+TextureCache<P>::QueueAsyncDecode\([\s\S]{0,6000}", tc_h)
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
        self.assertIn("CURRENT_NX2_CACHE_VER = 10", pc_cpp)
        self.assertIn("has_warm_driver_cache", pc_cpp)
        self.assertIn("const size_t CRITICAL_BATCH_SIZE = has_warm_driver_cache", pc_cpp)
        self.assertIn("VULKAN_CACHE_FLUSH_PIPELINES = 200", pc_cpp)
        self.assertIn("VULKAN_CACHE_FLUSH_MIN_SECONDS = 120", pc_cpp)
        self.assertIn("vulkan_mesh.bin", pc_cpp)

        m_nfl = re.search(r"NotifyFrameTimeMs\([\s\S]{0,1800}?\n\}", pc_cpp)
        self.assertIsNotNone(m_nfl)
        self.assertIn("(std::max<size_t>)(2, base_worker_count / 2)", m_nfl.group(0))

        m_skip = re.search(r"PipelineCache::SkipUnbuiltDispatch\([\s\S]{0,1400}?\n\}", pc_cpp)
        self.assertIsNotNone(m_skip)
        self.assertIn("0x040074A01BF12000ULL", m_skip.group(0))
        self.assertIn("slice_cap = burst ? 1500 : native_wait_budget_us", m_skip.group(0))

        self.assertIn("native_wait_budget_us = 8000;", pc_h)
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
        gsv = read_src("src/core/hle/service/nx2_gsv.h")
        self.assertIn("040074A01BF12000", gsv)
        self.assertIn("0x04007EF01F8AE000ULL", gsv)
        self.assertIn("frames_ahead = true", gsv)
        self.assertIn("SubCreateGpuOnlyRegion", gsv)
        self.assertNotIn("m_cached_backings", gsv)
        self.assertNotIn("TakeCachedBacking", gsv)

        gs = read_src("src/core/game_settings.cpp")
        self.assertIn("sync_memory_operations", gs)
        self.assertIn("Settings::values.sync_memory_operations.SetValue(false)", gs)
        self.assertIn("0400D4201C6EA000", gs)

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
        gfp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        m_dkb = re.search(r"040074A01BF12000[\s\S]{0,2500}", gfp)
        self.assertIsNotNone(m_dkb)
        self.assertIn('{"Renderer\\\\enable_gpu_buffer_readback", "false"}', m_dkb.group(0))
        self.assertIn('{"Renderer\\\\vram_garbage_collection", "true"}', m_dkb.group(0))

        bc = read_src("src/video_core/buffer_cache/buffer_cache.h")
        self.assertIn("!Settings::IsCurrentProgramSwitch2()", bc)

        gsv = read_src("src/core/hle/service/nx2_gsv.h")
        m_rel = re.search(r"void\s+FreeReleasedRegions\(\)[\s\S]{0,600}", gsv)
        self.assertIsNotNone(m_rel)
        self.assertIn("ReleaseBacking(region.cpu_address", m_rel.group(0))

        core_cpp = read_src("src/core/core.cpp")
        pos_pre = core_cpp.find("SpirvOptimizeMode::Never")
        pos_setup = core_cpp.find("SetupForApplicationProcess(system, emu_window)")
        self.assertNotEqual(pos_pre, -1)
        self.assertLess(pos_pre, pos_setup)

        pc_cpp = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        m_nfl = re.search(r"NotifyFrameTimeMs\([\s\S]{0,600}", pc_cpp)
        self.assertIsNotNone(m_nfl)
        self.assertIn("Settings::IsCurrentProgramSwitch2()", m_nfl.group(0))
        self.assertIn("screen_sized_overlay", pc_cpp)

        vk_tc_h = read_src("src/video_core/renderer_vulkan/vk_texture_cache.h")
        self.assertIn("std::vector<TemporalHistory> temporal_histories;", vk_tc_h)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("temporal_histories", vk_tc)
        self.assertIn("IsSparseResidencyNonResidentStrict", vk_tc)

        tc_h = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("s2_expected = (std::max<u64>)((avail * 75) / 100", tc_h)
        self.assertIn("s2_critical = (std::max<u64>)((avail * 90) / 100", tc_h)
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

        gfp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        m_fe_prof = re.search(r"0x04007EF01F8AE000ULL[\s\S]{0,3500}\{0x04007EF01F8AE800ULL\}", gfp)
        self.assertIsNotNone(m_fe_prof)
        self.assertIn('{"Renderer\\\\use_reactive_flushing", "false"}', m_fe_prof.group(0))

        gfd_kt = read_src("src/android/app/src/main/java/org/yuzu/yuzu_emu/model/GameFixDatabase.kt")
        m_dkb_kt = re.search(r"0x040074A01BF12000L[\s\S]{0,3500}0x040074A018F32000L", gfd_kt)
        self.assertIsNotNone(m_dkb_kt)
        self.assertIn('"Renderer\\\\enable_gpu_buffer_readback" to "false"', m_dkb_kt.group(0))
        m_fe_kt = re.search(r"0x04007EF01F8AE000L[\s\S]{0,3500}0x04007EF01F8AE800L", gfd_kt)
        self.assertIsNotNone(m_fe_kt)
        self.assertIn('"Renderer\\\\use_reactive_flushing" to "false"', m_fe_kt.group(0))

        sbp = read_src("src/video_core/renderer_vulkan/vk_staging_buffer_pool.cpp")
        self.assertIn("for (size_t i = 16; i < NUM_LEVELS; ++i)", sbp)
        self.assertIn("ReleaseLevel(download_cache, i, true, i < reclaim_start_level)", sbp)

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
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/utils/GameEngine.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/GamePropertiesFragment.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/fragments/EmulationFragment.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/activities/EmulationActivity.kt",
            "src/android/app/src/main/java/org/yuzu/yuzu_emu/features/settings/model/view/SettingsItem.kt",
            "src/android/app/src/main/res/values/arrays.xml",
        ]
        for xml_path in sorted((REPO / "src/android/app/src/main/res").glob("values*/strings.xml")):
            files_to_scan.append(str(xml_path.relative_to(REPO)))

        for rel in files_to_scan:
            txt = read_src(rel)
            for d in FORBIDDEN_DASHES:
                self.assertNotIn(d, txt, f"Forbidden dash U+{ord(d):04X} in {rel}")
            if rel.endswith(".xml"):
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
            "game_engine_mode",
            "game_engine_mode_description",
            "game_engine_standard",
            "game_engine_banana_native",
            "game_engine_banana_missing_fallback",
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
        ):
            loc_root = ET.parse(str(REPO / "src/android/app/src/main/res" / folder / "strings.xml")).getroot()
            loc_keys = {el.attrib.get("name") for el in loc_root.findall("string")}
            for k in translatable_keys:
                self.assertIn(k, loc_keys, f"Missing {folder}:{k}")

        dict_txt = read_src("src/storm_switch/common/storm_i18n_dict.h")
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
        nx2 = read_src("src/core/hle/service/nx2_gsv.h")
        m = re.search(r"EDEN_NX2_VDEC_EOS_RELEASE_NOW[\s\S]{0,220}?\}\(\);", nx2)
        self.assertIsNotNone(m)
        self.assertIn("value != nullptr && value[0] == '1'", m.group(0))
        self.assertNotIn("value == nullptr", m.group(0))

    def test_03_nx2_dkb_native_gs_default_off_and_abi_v10(self):
        for rel in ("src/video_core/shader_cache.cpp", "src/video_core/shader_environment.cpp"):
            txt = read_src(rel)
            self.assertIn("EDEN_NX2_ENABLE_GS", txt, rel)
            self.assertIn("0x040074A01BF12000ULL", txt, rel)
            self.assertIn("0x040074A018F32000ULL", txt, rel)
            self.assertIn("env_native_gs != nullptr ? (env_native_gs[0] != '0') : !is_dkb", txt, rel)
        se = read_src("src/video_core/shader_environment.cpp")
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
        self.assertIn("g_code_cache_epoch", dyn64)
        self.assertIn("DisableVerification", dyn64)

        opts = read_src("src/dynarmic/src/dynarmic/ir/opt_passes.cpp")
        self.assertIn("StormTier2IROptimize", opts)

    def test_02_video_core_and_audio_improvements(self):
        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("draw_state.index_buffer.count <= 6 && draw_state.vertex_buffer.count <= 6", pc)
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
        self.assertIn("34800100", gr)
        self.assertIn('"19.0.1"', gr)
        self.assertEqual(read_src("GIT-RELEASE").strip(), "19.0.1")

        inst_p = REPO.parent / "installer" / "Program.cs"
        inst = inst_p.read_text(encoding="utf-8")
        self.assertIn('AppVersion = "19.0.1"', inst)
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
        self.assertIn("if (may_flush)", sw)
        self.assertIn("suboptimal_recreations", sw)

        bs = read_src("src/video_core/renderer_vulkan/vk_blit_screen.cpp")
        self.assertIn("bool waited_idle = false;", bs)
        self.assertIn("} else if (layout.width != frame->width || layout.height != frame->height) {", bs)

        pc = read_src("src/video_core/renderer_vulkan/vk_pipeline_cache.cpp")
        self.assertIn("if (is_2d_ui_or_font && (!has_presented_native_frame || is_switch2_title))", pc)
        self.assertIn("(is_switch2_title ? 64ULL : 256ULL)", pc)

    def test_03_startup_design_titledb_gamelist_and_dkb_profile(self):
        sde = read_src("src/storm_switch/common/storm_design_engine.cpp")
        self.assertNotIn(".arg(pal.border, t.deepShadow.name()", sde)
        self.assertIn(".arg(pal.border, pal.inputBg, pal.accent, t.accentLight.name());", sde)
        self.assertNotIn("pal.inputBg, pal.card, pal.textPrimary, pal.border, t.inputRadius", sde)
        self.assertNotIn("pal.inputBg, pal.textSecondary, pal.border, t.btnRadius", sde)

        tdb = read_src("src/qt_common/titledb.cpp")
        self.assertIn("titledb_cache_v1.bin", tdb)
        self.assertIn("TryLoadBinaryTitleDB", tdb)

        gl = read_src("src/storm_switch/game/game_list.cpp")
        self.assertIn("m_filter_update_timer", gl)

        gm = read_src("src/qt_common/game_list/model.cpp")
        self.assertIn("qDeleteAll(entry_items);", gm)
        self.assertIn("m_confirmed_full_paths", gm)

        gfd = read_src("src/storm_switch/game_fix_dialog.cpp")
        self.assertIn("if (m_force_show)", gfd)

        gfp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        idx_dkb = gfp.find("0x040074A01BF12000ULL")
        self.assertGreater(idx_dkb, 0)
        dkb_block = gfp[idx_dkb:idx_dkb + 2500]
        self.assertIn('{"Renderer\\\\vram_budget_governor", "false"}', dkb_block)
        self.assertIn('{"Cpu\\\\cpu_accuracy", "0"}', dkb_block)


class TestImprovements1892(unittest.TestCase):
    def test_01_native_gs_address_and_shader_fail_diag(self):
        ltm = read_src("src/shader_recompiler/frontend/ampere/lower_to_maxwell.h")
        self.assertIn("u64 native_code_address{};", ltm)
        self.assertIn(".native_code_address = options.native_code_address,", ltm)
        self.assertIn("entry.native_code_address == native_code_address", ltm)

        se = read_src("src/video_core/shader_environment.cpp")
        self.assertIn(".native_code_address = program_base + native_header_size,", se)
        self.assertIn('WriteGameDiag(\n                    "SHADER.FAIL"', se)

        sc = read_src("src/video_core/shader_cache.cpp")
        self.assertIn('WriteGameDiag(\n                    "SHADER.SKIP"', sc)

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

        mw = read_src("src/storm_switch/main_window.cpp")
        self.assertIn("if (++s_fps_log_counter >= 40)", mw)
        cm = read_src("src/core/cpu_manager.cpp")
        self.assertIn('LOG_DEBUG(Core_ARM, "MultiCoreRunGuestThread entered on core {}"', cm)

    def test_03_arm_dynarmic_noexec_site_cache_and_vdec_diag(self):
        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("tls_noexec_sites", arm64)
        self.assertIn('WriteGameDiag(\n                            "ARM.FAULT"', arm64)
        self.assertIn("m_parent.LogBacktrace(m_process);", arm64)

        gsv = read_src("src/core/hle/service/nx2_gsv.h")
        self.assertIn('WriteGameDiag(\n                "VDEC.FRAME"', gsv)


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
        self.assertIn("logging_instance->dedup_map.size() > 4096", lc)

    def test_03_yuzu_rc_numeric_version_1893(self):
        rc = read_src("src/storm_switch/yuzu.rc")
        self.assertIn("FILEVERSION     19,0,1,0", rc)
        self.assertIn("PRODUCTVERSION  19,0,1,0", rc)
        self.assertIn('"19.0.1.0\\0"', rc)
        self.assertIn('"19.0.1\\0"', rc)


class TestImprovements1894(unittest.TestCase):
    def test_01_accelerate_dma_buffer_copy_collects_nx2_list_copies(self):
        vk_rast = read_src("src/video_core/renderer_vulkan/vk_rasterizer.cpp")
        m = re.search(r"bool AccelerateDMA::BufferCopy\([\s\S]{0,700}?return copied;\s*\}", vk_rast)
        self.assertIsNotNone(m)
        body = m.group(0)
        self.assertIn("buffer_cache.Nx2CollectListCopies(true);", body)
        self.assertIn("buffer_cache.Nx2CollectListCopies(false);", body)
        self.assertIn("buffer_cache.Nx2CopyListPages(scheduler.CurrentTick())", body)

    def test_02_nx2_vdec_midclip_chroma_telemetry(self):
        nx2 = read_src("src/core/hle/service/nx2_gsv.h")
        self.assertIn("if (log_frame_diag || m_frames_out == 59)", nx2)
        self.assertIn("u_avg={} v_avg={}", nx2)


class TestImprovements1895(unittest.TestCase):
    def test_01_memory_manager_coalesced_remap_invalidation(self):
        mm = read_src("src/video_core/memory_manager.cpp")
        m_pt = re.search(r"GPUVAddr MemoryManager::PageTableOp\([\s\S]{0,2500}?\n\}", mm)
        self.assertIsNotNone(m_pt)
        self.assertIn("page_table[index] != sub_value", m_pt.group(0))
        self.assertIn("flush_dirty();", m_pt.group(0))
        m_bp = re.search(r"GPUVAddr MemoryManager::BigPageTableOp\([\s\S]{0,3000}?\n\}", mm)
        self.assertIsNotNone(m_bp)
        self.assertIn("big_page_table_dev[index] != sub_value", m_bp.group(0))
        self.assertIn("flush_dirty();", m_bp.group(0))

    def test_02_texture_cache_unwritten_sparse_persistence(self):
        tc = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn("} else if (Tegra::Nx2SparseUnwritten(image.gpu_addr, image.guest_size_bytes)) {", tc)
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
        self.assertIn('"TEX.HINT"', ii)

        tc = read_src("src/video_core/texture_cache/texture_cache.h")
        self.assertIn('"TEX.REJECT"', tc)
        self.assertIn('"TEX.SPARSE"', tc)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn('"TEX.SPARSE_BIND"', vk_tc)

        kc = read_src("src/video_core/engines/kepler_compute.cpp")
        self.assertIn('"COMP.SKIP"', kc)

        sc = read_src("src/video_core/shader_cache.cpp")
        self.assertIn('"GS.SKIP_INFO"', sc)
        self.assertIn("env_native_gs != nullptr ? (env_native_gs[0] != '0') : !is_dkb", sc)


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
        self.assertIn("if (!is_turnip) {\n                last_descriptor_payload.assign", gp_cpp)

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

        mw = read_src("src/storm_switch/main_window.cpp")
        self.assertIn("high_rate ? 8 : 150", mw)
        self.assertIn("StartSilentCheatsSync", mw)
        self.assertIn("if (!emulation_running)", mw)
        self.assertIn("s_ram_sample_counter", mw)

        vk_tc = read_src("src/video_core/renderer_vulkan/vk_texture_cache.cpp")
        self.assertIn("Settings::IsCurrentProgramSwitch2() ? 5120U : 16384U", vk_tc)

    def test_03_jit_icache_scheduler_chunk_and_early_dce(self):
        vk_sh = read_src("src/video_core/renderer_vulkan/vk_scheduler.h")
        self.assertIn("std::array<u8, 0x20000> data{}", vk_sh)

        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertNotIn("tls_last_icache_inv_page", arm64)
        self.assertIn("g_code_cache_epoch.fetch_add(1, std::memory_order_release);", arm64)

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
        self.assertIn("STORM CORE", info)
        self.assertIn("STORM COMPILER", info)
        self.assertIn("19.0.1", info)

        ls = read_src("src/storm_switch/loading_screen.cpp")
        self.assertIn("STORM COMPILER", ls)
        self.assertIn("fadeout_animation->setDuration(60)", ls)

        mw = read_src("src/storm_switch/main_window.cpp")
        self.assertIn("QThreadPool::globalInstance()->start([started_prog_id]", mw)

        ncz = read_src("src/core/file_sys/ncz_virtual_file.cpp")
        self.assertIn("SolidPooledZstdDeleter", ncz)
        self.assertIn("section_cipher.emplace", ncz)

        gpu = read_src("src/video_core/gpu.cpp")
        self.assertIn("std::deque<std::function<void()>> sync_requests;", gpu)

        ks = read_src("src/core/hle/kernel/k_scheduler.cpp")
        self.assertIn("std::this_thread::yield();", ks)

        arm64 = read_src("src/core/arm/dynarmic/arm_dynarmic_64.cpp")
        self.assertIn("g_last_code_page.process == m_process", arm64)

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
        self.assertIn("STORM_SWITCH_19.0.1_Setup", csproj)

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
        self.assertIn("MatchesAndPopulate", pc_cpp)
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
        pm = read_src("src/core/file_sys/patch_manager.cpp")
        self.assertIn("RepairDarkestDungeonFilelistIfCorrupted", pm)
        self.assertIn("0x01008F1008DA6000ULL", pm)
        self.assertIn("0x01008F1008C06000ULL", pm)
        self.assertIn('ends_with(".dds")', pm)
        self.assertIn("{}.png,{},{}\\r\\n", pm)
        self.assertRegex(pm, r"RepairDarkestDungeonFilelistIfCorrupted\s*\(\s*romfs\s*,\s*title_id\s*,\s*type\s*\)")

    def test_02_gamefix_profiles_darkest_dungeon_and_dispatch(self):
        gp = read_src("src/core/hle/service/game_fix_profiles.cpp")
        for tid in ("01008F1008DA6000", "01008BA02525A000"):
            m = re.search(rf"0x{tid}ULL[\s\S]{{0,4500}}?\n\s*\}}", gp, re.IGNORECASE)
            self.assertIsNotNone(m, f"Missing profile block for {tid}")
            block = m.group(0)
            self.assertIn('{"Renderer\\\\accelerate_astc", "1"}', block)
            self.assertNotIn('{"Renderer\\\\accelerate_astc", "2"}', block)
            self.assertIn('{"Renderer\\\\enable_gpu_buffer_readback", "false"}', block)
        m_dd = re.search(r"0x01008F1008DA6000ULL[\s\S]{0,4500}?\n\s*\}", gp, re.IGNORECASE)
        self.assertIn('{"Renderer\\\\vram_budget_governor", "false"}', m_dd.group(0))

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


if __name__ == "__main__":
    unittest.main(verbosity=2)
