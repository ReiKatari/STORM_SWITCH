from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read_text(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def main() -> int:
    errors: list[str] = []

    tc = read_text("src/video_core/texture_cache/texture_cache.h")
    util_h = read_text("src/video_core/texture_cache/util.h")
    util_cpp = read_text("src/video_core/texture_cache/util.cpp")
    astc_cpp = read_text("src/video_core/textures/astc.cpp")
    renderer_vk = read_text("src/video_core/renderer_vulkan/renderer_vulkan.cpp")

    if "single_layer_info" in tc:
        errors.append("texture_cache.h still contains single_layer_info (ASTC BC3 size mismatch bug)")

    if not re.search(
        r"CalculateSliceConvertedSizeBytes\([^;]*recompression_override\s*=\s*std::nullopt",
        util_h,
        re.S,
    ):
        errors.append("util.h CalculateSliceConvertedSizeBytes missing recompression_override parameter")

    if not re.search(
        r"ConvertImage\([^;]*recompression_override\s*=\s*std::nullopt",
        util_h,
        re.S,
    ):
        errors.append("util.h ConvertImage missing recompression_override parameter")

    if util_cpp.count("recompression_override.value_or(EffectiveAstcRecompression(info))") < 2:
        errors.append("util.cpp must use recompression_override.value_or(...) in both CalculateSliceConvertedSizeBytes and ConvertImage")

    if "required_out_bytes > static_cast<u64>(output.size() - output_offset)" not in util_cpp:
        errors.append("util.cpp ConvertImage missing output buffer bounds guard")

    if util_cpp.count("required_out_bytes > static_cast<u64>(output.size() - output_offset)") < 2:
        errors.append("util.cpp ConvertImage must guard both ASTC uncompressed and BCn output paths")

    if "output.size()) < required_out_bytes" not in astc_cpp:
        errors.append("astc.cpp ASTC::Decompress missing output.size() < required_out_bytes check")

    if "if (block_offset + 16 > data.size())" not in astc_cpp:
        errors.append("astc.cpp ASTC::Decompress missing input block bounds check")

    if "if (row_off + copy_bytes <= output.size())" not in astc_cpp:
        errors.append("astc.cpp ASTC::Decompress missing per-row output bounds check")

    # Verify UploadLargeImage, TickAsyncSparseUpload, QueueAsyncDecode, and UploadImageContents pass recompression
    for fn_sig in (
        "void TextureCache<P>::UploadImageContents(",
        "void TextureCache<P>::UploadLargeImage(",
        "void TextureCache<P>::QueueAsyncDecode(",
        "void TextureCache<P>::TickAsyncSparseUpload(",
    ):
        idx = tc.find(fn_sig)
        if idx < 0:
            errors.append(f"texture_cache.h missing {fn_sig}")
            continue
        # Search within the body segment up to the next template header
        nxt = tc.find("\ntemplate <class P>", idx + len(fn_sig))
        body = tc[idx : nxt if nxt > 0 else len(tc)]
        if "ConvertImage(" not in body:
            errors.append(f"{fn_sig} missing ConvertImage call")
            continue
        if "recompression" not in body:
            errors.append(f"{fn_sig} missing recompression snapshot")
        if fn_sig.endswith("::UploadImageContents("):
            if "ConvertImage(unswizzle_data_buffer, image.info, mapped_span, copies, recompression);" not in body:
                errors.append("UploadImageContents must pass recompression to ConvertImage")
        if fn_sig.endswith("::UploadLargeImage("):
            if "CalculateSliceConvertedSizeBytes(info, level, recompression)" not in body:
                errors.append("UploadLargeImage must pass recompression to CalculateSliceConvertedSizeBytes")
            if "align_bcn_row" not in body or "Common::AlignUp(level_size.width, 4U)" not in body or "Common::AlignUp(level_size.height, 4U)" not in body:
                errors.append("UploadLargeImage all_zero branch must align BCn row length and image height to 4")
            if "ConvertImage(unswizzle_data_buffer, info, dst_span, std::span{&copy, 1},\n                             recompression);" not in body:
                errors.append("UploadLargeImage must pass full info and recompression to ConvertImage")
        if fn_sig.endswith("::QueueAsyncDecode("):
            if "ConvertImage(input, info, preallocated_span, copies_span, recompression);" not in body:
                errors.append("QueueAsyncDecode preallocated path must pass recompression to ConvertImage")
            if "ConvertImage(input, info, async_decode->decoded_data, copies_span, recompression);" not in body:
                errors.append("QueueAsyncDecode decoded_data path must pass recompression to ConvertImage")
        if fn_sig.endswith("::TickAsyncSparseUpload("):
            if "CalculateSliceConvertedSizeBytes(info, level, recompression)" not in body:
                errors.append("TickAsyncSparseUpload must pass recompression to CalculateSliceConvertedSizeBytes")
            if "[slice = std::move(slice), info, recompression, layer]" not in body:
                errors.append("TickAsyncSparseUpload worker lambda must capture full info and recompression")
            if "align_bcn_row =\n                    task.is_astc && recompression != Settings::AstcRecompression::Uncompressed;" not in body:
                errors.append("TickAsyncSparseUpload all_zero branch must use snapshotted recompression")

    # Check destructor ordering in RendererVulkan::~RendererVulkan()
    dtor_idx = renderer_vk.find("RendererVulkan::~RendererVulkan()")
    if dtor_idx < 0:
        errors.append("renderer_vulkan.cpp missing ~RendererVulkan()")
    else:
        dtor_body = renderer_vk[dtor_idx : dtor_idx + 500]
        cancel_pos = dtor_body.find("rasterizer.CancelPendingAsyncWork();")
        sched_pos = dtor_body.find("scheduler.Shutdown();")
        disable_pos = dtor_body.find("VideoCommon::SetSelectiveAstcBc3Enabled(false);")
        if cancel_pos < 0 or sched_pos < 0 or disable_pos < 0 or not (cancel_pos < sched_pos < disable_pos):
            errors.append("~RendererVulkan must call CancelPendingAsyncWork() before scheduler.Shutdown() and SetSelectiveAstcBc3Enabled(false)")

    # Check non-blocking SignalShutdownAsync and deferred CloseServices invariants
    gpu_cpp = read_text("src/video_core/gpu.cpp")
    sig_idx = gpu_cpp.find("void SignalShutdown()")
    if sig_idx < 0:
        errors.append("gpu.cpp missing GPU::Impl::SignalShutdown()")
    else:
        notify_idx = gpu_cpp.find("void NotifyShutdown()", sig_idx)
        sig_body = gpu_cpp[sig_idx : notify_idx if notify_idx > 0 else sig_idx + 800]
        gt_pos = sig_body.find("gpu_thread.SignalShutdown();")
        async_pos = sig_body.find("rast->SignalShutdownAsync();")
        if gt_pos < 0 or async_pos < 0 or not (gt_pos < async_pos):
            errors.append("GPU::Impl::SignalShutdown() must call gpu_thread.SignalShutdown() before rast->SignalShutdownAsync()")
        if "CancelPendingAsyncWork" in sig_body:
            errors.append("GPU::Impl::SignalShutdown() must not call blocking CancelPendingAsyncWork()")

    for fn_sig in ("void TextureCache<P>::UploadLargeImage(", "void TextureCache<P>::TickAsyncSparseUpload("):
        idx = tc.find(fn_sig)
        nxt = tc.find("\ntemplate <class P>", idx + len(fn_sig))
        body = tc[idx : nxt if nxt > 0 else len(tc)]
        if "shutting_down_async.load(std::memory_order_acquire)" not in body:
            errors.append(f"{fn_sig} must check shutting_down_async to abort cleanly on shutdown")

    core_cpp = read_text("src/core/core.cpp")
    sm_idx = core_cpp.find("void ShutdownMainProcess()")
    if sm_idx < 0:
        sm_idx = core_cpp.find("ShutdownMainProcess(")
    cpu_pos = core_cpp.find("cpu_manager.Shutdown();", sm_idx)
    def_pos = core_cpp.find("kernel.FinalizeDeferredServices();", sm_idx)
    if cpu_pos < 0 or def_pos < 0 or not (cpu_pos < def_pos):
        errors.append("ShutdownMainProcess() must call kernel.FinalizeDeferredServices() after cpu_manager.Shutdown()")

    # Check StormFallbackTranslator safe base detachment on MainWindow teardown (boot2 0xC0000005 UAF)
    i18n_cpp = read_text("src/storm_switch/main_window_i18n.cpp")
    for token in ("mutable std::shared_mutex base_mutex;", "void SetBase(QTranslator* next_base)", "void StormDetachFallbackTranslator(QTranslator* base_translator)"):
        if token not in i18n_cpp:
            errors.append(f"main_window_i18n.cpp missing {token}")
    mw_cpp = read_text("src/storm_switch/main_window.cpp")
    mw_dtor_idx = mw_cpp.find("MainWindow::~MainWindow()")
    if mw_dtor_idx < 0 or "StormDetachFallbackTranslator(&translator);" not in mw_cpp[mw_dtor_idx:]:
        errors.append("main_window.cpp MainWindow::~MainWindow() must call StormDetachFallbackTranslator(&translator);")

    if errors:
        print("FAIL verify_nx2_astc_invariants:")
        for e in errors:
            print(f"  - {e}")
        return 1

    print("PASS verify_nx2_astc_invariants: all ASTC/BC3 snapshot, alignment, bounds, and shutdown invariants hold.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
