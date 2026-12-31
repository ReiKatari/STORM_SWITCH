// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.annotation.SuppressLint
import android.content.DialogInterface
import android.content.pm.ActivityInfo
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.RectF
import android.util.LruCache
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.ImageView
import com.google.android.material.slider.Slider
import androidx.activity.OnBackPressedCallback
import androidx.annotation.StringRes
import androidx.appcompat.widget.PopupMenu
import androidx.core.graphics.Insets
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.isVisible
import androidx.drawerlayout.widget.DrawerLayout
import androidx.lifecycle.lifecycleScope
import androidx.preference.PreferenceManager
import androidx.window.layout.FoldingFeature
import androidx.window.layout.WindowLayoutInfo
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.databinding.DialogOverlayAdjustBinding
import org.yuzu.yuzu_emu.dialogs.QuickSettings
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings.EmulationOrientation
import org.yuzu.yuzu_emu.overlay.model.OverlayControl
import org.yuzu.yuzu_emu.overlay.model.OverlayLayout
import org.yuzu.yuzu_emu.utils.InputHandler
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.ViewUtils.setVisible
import kotlin.math.roundToInt
import kotlin.or

/**
 * B-08: Dedicated controller for the touch input overlay, auto-hide, custom overlay actions,
 * physical controller visibility switching, orientation, and foldable screen layouts.
 */
internal class EmulationOverlayController(
    private val fragment: EmulationFragment
) {
    internal var controllerInputReceived = false
    internal var hasPhysicalControllerConnected = false
    private var overlayHiddenByPhysicalController = false
    private var wasInputOverlayAutoHidden = false
    private var overlayTouchActive = false
    internal var isInFoldableLayout = false
    private var bezelOverlayView: ImageView? = null
    private var bezelLoadJob: Job? = null
    private var bezelLayoutListenerAttached = false
    private var activeBezelCutout: RectF? = null
    private var activeBezelAspect: Float = 0f
    private val bezelBitmapCache = object : LruCache<String, Bitmap>(16 * 1024) {
        override fun sizeOf(key: String, value: Bitmap): Int =
            (value.allocationByteCount / 1024).coerceAtLeast(1)
    }

    private val _binding get() = fragment.bindingOrNull
    private val binding get() = fragment.bindingOrNull!!
    private val isAdded get() = fragment.isAdded
    private val context get() = fragment.context
    private val activity get() = fragment.activity
    private val resources get() = fragment.resources
    private val viewLifecycleOwner get() = fragment.viewLifecycleOwner
    private val parentFragmentManager get() = fragment.parentFragmentManager
    private val childFragmentManager get() = fragment.childFragmentManager
    private fun requireContext() = fragment.requireContext()
    private fun requireActivity() = fragment.requireActivity()
    private fun getString(@StringRes resId: Int) = fragment.getString(resId)
    private fun getString(@StringRes resId: Int, vararg formatArgs: Any) =
        fragment.getString(resId, *formatArgs)

    private val args get() = fragment.args
    private val game get() = fragment.game
    private val handler get() = fragment.handler
    private val emulationActivity get() = fragment.emulationActivity
    private val emulationState get() = fragment.emulationState
    private val isQuickSettingsMenuOpen get() = fragment.isQuickSettingsMenuOpen

    private fun onConfigurationChanged(newConfig: Configuration) =
        fragment.onConfigurationChanged(newConfig)
    private fun pauseEmulationAndCaptureFrame() = fragment.pauseEmulationAndCaptureFrame()
    private fun resumeEmulationFromUi() = fragment.resumeEmulationFromUi()
    private fun quickSaveSlot(slot: Int = 1) = fragment.quickSaveSlot(slot)
    private fun quickLoadSlot(slot: Int = 1) = fragment.quickLoadSlot(slot)
    private fun toggleFastForward() = fragment.toggleFastForward()
    private fun toggleQuickSpeedLimit() = fragment.toggleQuickSpeedLimit()
    private fun showEdenSnackbar(text: String, isSuccess: Boolean = true) =
        fragment.showEdenSnackbar(text, isSuccess)
    private fun updateShowStatsOverlay() = fragment.updateShowStatsOverlay()
    private fun updateSocOverlay() = fragment.updateSocOverlay()
    private fun updateDeviceLoadOverlay() = fragment.updateDeviceLoadOverlay()
    private fun updateQuickOverlayMenuEntry(isVisible: Boolean) =
        fragment.updateQuickOverlayMenuEntry(isVisible)

    fun destroy() {
        _binding?.surfaceInputOverlay?.touchEventListener = null
        overlayTouchActive = false
        bezelLoadJob?.cancel()
        bezelLoadJob = null
        bezelOverlayView?.setImageDrawable(null)
        bezelOverlayView = null
        activeBezelCutout = null
        activeBezelAspect = 0f
        bezelBitmapCache.evictAll()
    }

    fun setupOverlayGamelessEditMode() {
        binding.surfaceInputOverlay.post {
            binding.surfaceInputOverlay.refreshControls(gameless = true)
        }

        binding.doneControlConfig.setOnClickListener {
            finishOverlayGamelessEditMode()
        }

        binding.doneControlConfig.visibility = View.VISIBLE
        binding.surfaceInputOverlay.setIsInEditMode(true)
        binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
        binding.surfaceInputOverlay.visibility = View.VISIBLE
        binding.loadingIndicator.visibility = View.GONE

        // in gameless edit mode, back = done
        requireActivity().onBackPressedDispatcher.addCallback(
            viewLifecycleOwner,
            object : OnBackPressedCallback(true) {
                override fun handleOnBackPressed() {
                    finishOverlayGamelessEditMode()
                }
            }
        )
    }

    fun finishOverlayGamelessEditMode() {
        binding.surfaceInputOverlay.setIsInEditMode(false)
        NativeConfig.saveGlobalConfig()
        requireActivity().finish()
    }

    fun resetInputOverlay() {
        IntSetting.OVERLAY_SCALE.reset()
        IntSetting.OVERLAY_OPACITY.reset()
        binding.surfaceInputOverlay.post {
            binding.surfaceInputOverlay.resetLayoutVisibilityAndPlacement()
            binding.surfaceInputOverlay.resetIndividualControlScale()
        }
    }

    @SuppressLint("SourceLockedOrientationActivity")
    fun updateOrientation() {
        if (isQuickSettingsMenuOpen) {
            return
        }
        emulationActivity?.let {
            val orientationSetting =
                EmulationOrientation.from(IntSetting.RENDERER_SCREEN_LAYOUT.getInt())
            val targetOrientation = when (orientationSetting) {
                EmulationOrientation.Unspecified -> ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
                EmulationOrientation.SensorLandscape ->
                    ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE

                EmulationOrientation.Landscape -> ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                EmulationOrientation.ReverseLandscape ->
                    ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE

                EmulationOrientation.SensorPortrait ->
                    ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT

                EmulationOrientation.Portrait -> ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
                EmulationOrientation.ReversePortrait ->
                    ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT
            }
            if (it.requestedOrientation != targetOrientation) {
                it.requestedOrientation = targetOrientation
            }
        }
    }

    fun updateScreenLayout() {
        val b = _binding ?: return
        // Keep SurfaceView full-screen (MATCH_PARENT x MATCH_PARENT) unless an optional bezel
        // manifest cutout is active, so Vulkan WindowAdaptPass handles all aspect ratios cleanly.
        b.surfaceEmulation.setAspectRatio(null)
        b.surfaceEmulation.holder.setSizeFromLayout()
        applyBezelOverlayLayout(b)
        if (!isQuickSettingsMenuOpen) {
            emulationActivity?.buildPictureInPictureParams()
            updateOrientation()
        }
    }

    private fun ensureBezelOverlayView(b: org.yuzu.yuzu_emu.databinding.FragmentEmulationBinding): ImageView {
        bezelOverlayView?.let { return it }
        val iv = ImageView(requireContext()).apply {
            scaleType = ImageView.ScaleType.FIT_CENTER
            isClickable = false
            isFocusable = false
            visibility = View.GONE
        }
        val insertIdx = (b.emulationContainer.indexOfChild(b.surfaceEmulation) + 1)
            .coerceIn(0, b.emulationContainer.childCount)
        b.emulationContainer.addView(
            iv,
            insertIdx,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )
        if (!bezelLayoutListenerAttached) {
            bezelLayoutListenerAttached = true
            b.emulationContainer.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ ->
                _binding?.let { syncSurfaceWithBezelCutout(it) }
            }
        }
        bezelOverlayView = iv
        return iv
    }

    private fun syncSurfaceWithBezelCutout(b: org.yuzu.yuzu_emu.databinding.FragmentEmulationBinding) {
        val iv = bezelOverlayView
        val cutout = activeBezelCutout
        val bezelAspect = activeBezelAspect
        val cw = b.emulationContainer.width.toFloat()
        val ch = b.emulationContainer.height.toFloat()
        if (iv != null && iv.visibility == View.VISIBLE && cutout != null && bezelAspect > 0f && cw > 10f && ch > 10f) {
            val fittedW: Float
            val fittedH: Float
            if (cw / ch > bezelAspect) {
                fittedH = ch
                fittedW = fittedH * bezelAspect
            } else {
                fittedW = cw
                fittedH = fittedW / bezelAspect
            }
            val bezelLeft = (cw - fittedW) * 0.5f
            val bezelTop = (ch - fittedH) * 0.5f
            val cutW = (fittedW * cutout.width()).roundToInt().coerceAtLeast(120)
            val cutH = (fittedH * cutout.height()).roundToInt().coerceAtLeast(90)
            val cutLeft = (bezelLeft + fittedW * cutout.left).roundToInt()
            val cutTop = (bezelTop + fittedH * cutout.top).roundToInt()
            val lp = b.surfaceEmulation.layoutParams as? FrameLayout.LayoutParams
                ?: FrameLayout.LayoutParams(cutW, cutH)
            if (lp.width != cutW || lp.height != cutH || lp.leftMargin != cutLeft || lp.topMargin != cutTop) {
                lp.width = cutW
                lp.height = cutH
                lp.leftMargin = cutLeft
                lp.topMargin = cutTop
                lp.gravity = Gravity.TOP or Gravity.START
                b.surfaceEmulation.layoutParams = lp
            }
            return
        }

        val existing = b.surfaceEmulation.layoutParams as? FrameLayout.LayoutParams
        if (existing == null ||
            existing.width != ViewGroup.LayoutParams.MATCH_PARENT ||
            existing.height != ViewGroup.LayoutParams.MATCH_PARENT ||
            existing.leftMargin != 0 ||
            existing.topMargin != 0 ||
            existing.gravity != Gravity.CENTER
        ) {
            val params = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
            params.gravity = Gravity.CENTER
            b.surfaceEmulation.layoutParams = params
        }
    }

    private fun calculateBezelInSampleSize(opts: BitmapFactory.Options, reqW: Int, reqH: Int): Int {
        val h = opts.outHeight
        val w = opts.outWidth
        var sample = 1
        if (h > reqH || w > reqW) {
            val halfH = h / 2
            val halfW = w / 2
            while ((halfH / sample) >= reqH && (halfW / sample) >= reqW) {
                sample *= 2
            }
        }
        return sample.coerceAtLeast(1)
    }

    private fun applyBezelOverlayLayout(b: org.yuzu.yuzu_emu.databinding.FragmentEmulationBinding) {
        val ctx = context ?: return
        val prefs = PreferenceManager.getDefaultSharedPreferences(ctx)
        val skin3dEnabled = prefs.getBoolean("video_skin3d_enabled", false)
        val skin3dStyle = prefs.getString("video_skin3d_style", "classic_3d") ?: "classic_3d"
        val useSkin3d = skin3dEnabled &&
            !skin3dStyle.equals("none", ignoreCase = true) &&
            !skin3dStyle.equals("off", ignoreCase = true)
        val bezelEnabled = prefs.getBoolean("video_bezel_enabled", false)
        val bezelStyle = prefs.getString("video_bezel_style", "hardware_art") ?: "hardware_art"
        val useBezel = !useSkin3d && bezelEnabled &&
            !bezelStyle.equals("none", ignoreCase = true) &&
            !bezelStyle.equals("off", ignoreCase = true)

        if (!useSkin3d && !useBezel) {
            bezelLoadJob?.cancel()
            activeBezelCutout = null
            activeBezelAspect = 0f
            bezelOverlayView?.visibility = View.GONE
            bezelOverlayView?.setImageDrawable(null)
            syncSurfaceWithBezelCutout(b)
            return
        }

        val iv = ensureBezelOverlayView(b)
        val opacity = if (useSkin3d) {
            (prefs.getInt("video_skin3d_opacity", 100).coerceIn(25, 100) / 100f)
        } else {
            (prefs.getInt("video_bezel_opacity", 94).coerceIn(25, 100) / 100f)
        }
        val dm = resources.displayMetrics
        val reqW = b.emulationContainer.width.takeIf { it > 0 } ?: dm.widthPixels.coerceAtLeast(640)
        val reqH = b.emulationContainer.height.takeIf { it > 0 } ?: dm.heightPixels.coerceAtLeast(360)
        val isPortrait = resources.configuration.orientation == Configuration.ORIENTATION_PORTRAIT

        bezelLoadJob?.cancel()
        bezelLoadJob = viewLifecycleOwner.lifecycleScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val assetRel: String
                    val cutout: RectF
                    if (useSkin3d) {
                        val json = ctx.assets.open("skins3d/skins3d_manifest.json").bufferedReader().use { it.readText() }
                        val arr = JSONObject(json).optJSONArray("skins") ?: return@runCatching null
                        var chosen: JSONObject? = null
                        for (i in 0 until arr.length()) {
                            val obj = arr.optJSONObject(i) ?: continue
                            if (i == 0) chosen = obj
                            val objStyle = obj.optString("style")
                            val objId = obj.optString("id")
                            if (objStyle.equals(skin3dStyle, ignoreCase = true) ||
                                objId.equals(skin3dStyle, ignoreCase = true)
                            ) {
                                chosen = obj
                                break
                            }
                        }
                        val entry = chosen ?: return@runCatching null
                        val fileRel = if (isPortrait) {
                            entry.optString("portraitAssetFile").ifBlank {
                                entry.optString("portraitFile").ifBlank { entry.optString("assetFile") }
                            }
                        } else {
                            entry.optString("landscapeAssetFile").ifBlank {
                                entry.optString("file").ifBlank { entry.optString("assetFile") }
                            }
                        }
                        if (fileRel.isBlank()) return@runCatching null
                        assetRel = "skins3d/$fileRel"
                        val cuts = entry.optJSONArray(if (isPortrait) "cutouts" else "landscapeCutouts")
                        val c0 = if (cuts != null && cuts.length() > 0) cuts.optJSONObject(0) else null
                        cutout = if (isPortrait) {
                            RectF(
                                (c0?.optDouble("left", entry.optDouble("portraitCutoutLeft", 0.06))
                                    ?: entry.optDouble("portraitCutoutLeft", 0.06)).toFloat(),
                                (c0?.optDouble("top", entry.optDouble("portraitCutoutTop", 0.14))
                                    ?: entry.optDouble("portraitCutoutTop", 0.14)).toFloat(),
                                (c0?.optDouble("right", entry.optDouble("portraitCutoutRight", 0.94))
                                    ?: entry.optDouble("portraitCutoutRight", 0.94)).toFloat(),
                                (c0?.optDouble("bottom", entry.optDouble("portraitCutoutBottom", 0.42))
                                    ?: entry.optDouble("portraitCutoutBottom", 0.42)).toFloat(),
                            )
                        } else {
                            RectF(
                                (c0?.optDouble("left", entry.optDouble("cutoutLeft", 0.14))
                                    ?: entry.optDouble("cutoutLeft", 0.14)).toFloat(),
                                (c0?.optDouble("top", entry.optDouble("cutoutTop", 0.08))
                                    ?: entry.optDouble("cutoutTop", 0.08)).toFloat(),
                                (c0?.optDouble("right", entry.optDouble("cutoutRight", 0.86))
                                    ?: entry.optDouble("cutoutRight", 0.86)).toFloat(),
                                (c0?.optDouble("bottom", entry.optDouble("cutoutBottom", 0.92))
                                    ?: entry.optDouble("cutoutBottom", 0.92)).toFloat(),
                            )
                        }
                    } else {
                        val json = ctx.assets.open("bezels/bezel_manifest.json").bufferedReader().use { it.readText() }
                        val arr = JSONObject(json).optJSONArray("bezels") ?: return@runCatching null
                        var chosen: JSONObject? = null
                        for (i in 0 until arr.length()) {
                            val obj = arr.optJSONObject(i) ?: continue
                            if (i == 0) chosen = obj
                            if (obj.optString("id").equals(bezelStyle, ignoreCase = true)) {
                                chosen = obj
                                break
                            }
                        }
                        val entry = chosen ?: return@runCatching null
                        val fileRel = if (isPortrait && entry.optString("portraitAssetFile").isNotBlank()) {
                            entry.optString("portraitAssetFile")
                        } else {
                            entry.optString("assetFile")
                        }
                        if (fileRel.isBlank()) return@runCatching null
                        assetRel = "bezels/$fileRel"
                        cutout = if (isPortrait && entry.optString("portraitAssetFile").isNotBlank()) {
                            RectF(
                                entry.optDouble("portraitCutoutLeft", 0.0602).toFloat(),
                                entry.optDouble("portraitCutoutTop", 0.2288).toFloat(),
                                entry.optDouble("portraitCutoutRight", 0.9398).toFloat(),
                                entry.optDouble("portraitCutoutBottom", 0.4512).toFloat(),
                            )
                        } else {
                            RectF(
                                entry.optDouble("cutoutLeft", 0.0802).toFloat(),
                                entry.optDouble("cutoutTop", 0.0796).toFloat(),
                                entry.optDouble("cutoutRight", 0.9198).toFloat(),
                                entry.optDouble("cutoutBottom", 0.9204).toFloat(),
                            )
                        }
                    }

                    val cacheKey = "$assetRel|${reqW}x$reqH"
                    val cached = bezelBitmapCache.get(cacheKey)
                    val bmp = if (cached != null && !cached.isRecycled) {
                        cached
                    } else {
                        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                        ctx.assets.open(assetRel).use { BitmapFactory.decodeStream(it, null, bounds) }
                        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@runCatching null
                        val opts = BitmapFactory.Options().apply {
                            inSampleSize = calculateBezelInSampleSize(bounds, reqW, reqH)
                            inPreferredConfig = Bitmap.Config.ARGB_8888
                        }
                        ctx.assets.open(assetRel).use { BitmapFactory.decodeStream(it, null, opts) }
                            ?.also { bezelBitmapCache.put(cacheKey, it) }
                    } ?: return@runCatching null
                    bmp to cutout
                }.getOrNull()
            }

            if (!isAdded || _binding == null) return@launch
            if (result != null) {
                val (bmp, cutout) = result
                activeBezelCutout = cutout
                activeBezelAspect = if (bmp.height > 0) bmp.width.toFloat() / bmp.height.toFloat() else 0f
                iv.alpha = opacity
                iv.setImageBitmap(bmp)
                iv.visibility = View.VISIBLE
            } else {
                activeBezelCutout = null
                activeBezelAspect = 0f
                iv.visibility = View.GONE
            }
            syncSurfaceWithBezelCutout(b)
        }
    }

    fun onAspectRatioChanged() {
        updateScreenLayout()
    }


    fun updateFoldableLayout(
        emulationActivity: EmulationActivity,
        newLayoutInfo: WindowLayoutInfo
    ) {
        val isFolding =
            (newLayoutInfo.displayFeatures.find { it is FoldingFeature } as? FoldingFeature)?.let {
                if (it.isSeparating) {
                    emulationActivity.requestedOrientation =
                        ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
                    if (it.orientation == FoldingFeature.Orientation.HORIZONTAL) {
                        // Restrict emulation and overlays to the top of the screen
                        binding.emulationContainer.layoutParams.height = it.bounds.top
                        // Restrict input and menu drawer to the bottom of the screen
                        binding.inputContainer.layoutParams.height = it.bounds.bottom
                        binding.inGameMenu.layoutParams.height = it.bounds.bottom

                        isInFoldableLayout = true
                        binding.surfaceInputOverlay.layout = OverlayLayout.Foldable
                    }
                }
                it.isSeparating
            } ?: false
        if (!isFolding) {
            binding.emulationContainer.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            binding.inputContainer.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            binding.inGameMenu.layoutParams.height = ViewGroup.LayoutParams.MATCH_PARENT
            isInFoldableLayout = false
            updateOrientation()
            onConfigurationChanged(resources.configuration)
        }
        binding.emulationContainer.requestLayout()
        binding.inputContainer.requestLayout()
        binding.inGameMenu.requestLayout()
    }

    fun showOverlayOptions() {
        val anchor = binding.inGameMenu.findViewById<View>(R.id.menu_overlay_controls)
        val popup = PopupMenu(requireContext(), anchor)

        popup.menuInflater.inflate(R.menu.menu_overlay_options, popup.menu)

        try {
            val fieldMPopup = PopupMenu::class.java.getDeclaredField("mPopup")
            fieldMPopup.isAccessible = true
            val mPopup = fieldMPopup.get(popup)
            mPopup?.javaClass?.getDeclaredMethod("setForceShowIcon", Boolean::class.javaPrimitiveType)
                ?.invoke(mPopup, true)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[EmulationOverlayController] ${err.message ?: "error"}")
        }

        popup.menu.apply {
            findItem(R.id.menu_show_stats_overlay).isChecked =
                BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
            findItem(R.id.menu_show_soc_overlay).isChecked =
                BooleanSetting.SHOW_SOC_OVERLAY.getBoolean()
            findItem(R.id.menu_show_load_overlay).isChecked =
                BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.getBoolean()
            findItem(R.id.menu_rel_stick_center).isChecked =
                BooleanSetting.JOYSTICK_REL_CENTER.getBoolean()
            findItem(R.id.menu_dpad_slide).isChecked = BooleanSetting.DPAD_SLIDE.getBoolean()
            findItem(R.id.menu_button_slide).isChecked = BooleanSetting.BUTTON_SLIDE.getBoolean()
            findItem(R.id.menu_snap_to_grid).isChecked =
                BooleanSetting.OVERLAY_SNAP_TO_GRID.getBoolean()
            findItem(R.id.menu_haptics).isChecked = BooleanSetting.HAPTIC_FEEDBACK.getBoolean()
            findItem(R.id.menu_touchscreen).isChecked = BooleanSetting.TOUCHSCREEN.getBoolean()
        }

        popup.setOnDismissListener { NativeConfig.saveGlobalConfig() }
        popup.setOnMenuItemClickListener {
            when (it.itemId) {
                R.id.menu_show_stats_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(it.isChecked)
                    updateShowStatsOverlay()
                    true
                }

                R.id.menu_show_soc_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_SOC_OVERLAY.setBoolean(it.isChecked)
                    updateSocOverlay()
                    updateDeviceLoadOverlay()
                    true
                }

                R.id.menu_show_load_overlay -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.SHOW_DEVICE_LOAD_OVERLAY.setBoolean(it.isChecked)
                    updateDeviceLoadOverlay()
                    true
                }

                R.id.menu_edit_overlay -> {
                    binding.drawerLayout.close()
                    binding.surfaceInputOverlay.requestFocus()
                    startConfiguringControls()
                    true
                }

                R.id.menu_snap_to_grid -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.OVERLAY_SNAP_TO_GRID.setBoolean(it.isChecked)
                    binding.surfaceInputOverlay.invalidate()
                    true
                }

                R.id.menu_adjust_overlay -> {
                    adjustOverlay()
                    true
                }

                R.id.menu_overlay_theme -> {
                    TouchOverlayStyleDialogFragment.newInstance {
                        binding.surfaceInputOverlay.refreshControls()
                    }.show(parentFragmentManager, TouchOverlayStyleDialogFragment.TAG)
                    true
                }

                R.id.menu_toggle_controls -> {
                    OverlayToggleDialogFragment.newInstance {
                        binding.surfaceInputOverlay.refreshControls()
                    }.show(parentFragmentManager, OverlayToggleDialogFragment.TAG)
                    true
                }


                R.id.menu_rel_stick_center -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.JOYSTICK_REL_CENTER.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_dpad_slide -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.DPAD_SLIDE.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_button_slide -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.BUTTON_SLIDE.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_haptics -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.HAPTIC_FEEDBACK.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_touchscreen -> {
                    it.isChecked = !it.isChecked
                    BooleanSetting.TOUCHSCREEN.setBoolean(it.isChecked)
                    true
                }

                R.id.menu_reset_overlay -> {
                    binding.drawerLayout.close()
                    resetInputOverlay()
                    true
                }

                else -> true
            }
        }

        popup.show()
    }

    @SuppressLint("SourceLockedOrientationActivity")
    fun startConfiguringControls() {
        // Lock the current orientation to prevent editing inconsistencies
        if (IntSetting.RENDERER_SCREEN_LAYOUT.getInt() == EmulationOrientation.Unspecified.int) {
            emulationActivity?.let {
                it.requestedOrientation =
                    if (resources.configuration.orientation == Configuration.ORIENTATION_PORTRAIT) {
                        ActivityInfo.SCREEN_ORIENTATION_USER_PORTRAIT
                    } else {
                        ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE
                    }
            }
        }
        binding.doneControlConfig.setVisible(true)
        binding.surfaceInputOverlay.setIsInEditMode(true)
    }

    fun stopConfiguringControls() {
        binding.doneControlConfig.setVisible(false)
        binding.surfaceInputOverlay.setIsInEditMode(false)
        // Unlock the orientation if it was locked for editing
        if (IntSetting.RENDERER_SCREEN_LAYOUT.getInt() == EmulationOrientation.Unspecified.int) {
            emulationActivity?.let {
                it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
            }
        }
        NativeConfig.saveGlobalConfig()
    }

    @SuppressLint("SetTextI18n")
    fun adjustOverlay() {
        val adjustBinding = DialogOverlayAdjustBinding.inflate(fragment.layoutInflater)
        adjustBinding.apply {
            inputScaleSlider.apply {
                valueTo = 150F
                value = IntSetting.OVERLAY_SCALE.getInt().toFloat()
                addOnChangeListener { _, value, _ ->
                    inputScaleValue.text = "${value.toInt()}%"
                }
                addOnSliderTouchListener(object : Slider.OnSliderTouchListener {
                    override fun onStartTrackingTouch(slider: Slider) {}
                    override fun onStopTrackingTouch(slider: Slider) {
                        setControlScale(slider.value.toInt())
                    }
                })
            }
            inputOpacitySlider.apply {
                valueTo = 100F
                value = IntSetting.OVERLAY_OPACITY.getInt().toFloat()
                addOnChangeListener { _, value, _ ->
                    inputOpacityValue.text = "${value.toInt()}%"
                    binding.surfaceInputOverlay.setLiveOpacity(value.toInt())
                }
                addOnSliderTouchListener(object : Slider.OnSliderTouchListener {
                    override fun onStartTrackingTouch(slider: Slider) {}
                    override fun onStopTrackingTouch(slider: Slider) {
                        setControlOpacity(slider.value.toInt())
                    }
                })
            }
            inputScaleValue.text = "${inputScaleSlider.value.toInt()}%"
            inputOpacityValue.text = "${inputOpacitySlider.value.toInt()}%"
        }

        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.emulation_control_adjust)
            .setView(adjustBinding.root)
            .setPositiveButton(android.R.string.ok) { _: DialogInterface?, _: Int ->
                NativeConfig.saveGlobalConfig()
            }
            .setNeutralButton(R.string.slider_default) { _: DialogInterface?, _: Int ->
                setControlScale(50)
                setControlOpacity(100)
                binding.surfaceInputOverlay.resetIndividualControlScale()
            }
            .show()
    }

    private fun setControlScale(scale: Int) {
        IntSetting.OVERLAY_SCALE.setInt(scale)
        binding.surfaceInputOverlay.refreshControls()
    }

    private fun setControlOpacity(opacity: Int) {
        IntSetting.OVERLAY_OPACITY.setInt(opacity)
        binding.surfaceInputOverlay.refreshControls()
    }

    fun setInsets() {
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.inGameMenu
        ) { v: View, windowInsets: WindowInsetsCompat ->
            val cutInsets: Insets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())
            var left = 0
            var right = 0
            if (v.layoutDirection == View.LAYOUT_DIRECTION_LTR) {
                left = cutInsets.left
            } else {
                right = cutInsets.right
            }

            v.setPadding(left, cutInsets.top, right, 0)

            windowInsets
        }

        val initialQuickSettingsPaddingTop = binding.quickSettingsSheet.paddingTop
        ViewCompat.setOnApplyWindowInsetsListener(binding.quickSettingsSheet) { v, insets ->
            val navInsets = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars())
            val systemBars = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.systemBars())
            if (v.layoutDirection == View.LAYOUT_DIRECTION_LTR) {
                v.setPadding(
                    systemBars.left,
                    initialQuickSettingsPaddingTop,
                    0,
                    navInsets.bottom
                )
            } else {
                v.setPadding(
                    0,
                    initialQuickSettingsPaddingTop,
                    systemBars.right,
                    navInsets.bottom
                )
            }
            insets
        }
    }

    fun handleOverlayCustomAction(controlId: String) {
        when (controlId) {
            OverlayControl.BUTTON_QUICK_SAVE.id -> {
                quickSaveSlot(1)
            }
            OverlayControl.BUTTON_QUICK_LOAD.id -> {
                quickLoadSlot(1)
            }
            OverlayControl.BUTTON_FAST_FORWARD.id -> {
                toggleFastForward()
            }
            OverlayControl.BUTTON_REWIND.id -> {
                quickLoadSlot(1)
            }
            OverlayControl.BUTTON_FRAME_STEP.id -> {
                if (fragment.isEmulationStateInitialized) {
                    if (emulationState.isPaused) {
                        resumeEmulationFromUi()
                        handler.postDelayed({
                            if (isAdded && fragment.isEmulationStateInitialized && !emulationState.isPaused) {
                                pauseEmulationAndCaptureFrame()
                            }
                        }, 16L)
                    } else {
                        pauseEmulationAndCaptureFrame()
                    }
                }
            }
            OverlayControl.BUTTON_AI_TRANSLATOR.id -> {
                binding.buttonFloatingTranslate.let { it.visibility = View.VISIBLE; it.performClick() }
            }
            OverlayControl.BUTTON_AUTO_FIX.id -> {
                val currentGame = game ?: args.game
                if (currentGame != null) {
                    AutoCorrectionDialogFragment.newInstance(currentGame)
                        .show(childFragmentManager, AutoCorrectionDialogFragment.TAG)
                }
            }
            OverlayControl.BUTTON_TURBO_HOLD.id -> {
                toggleFastForward()
            }
            OverlayControl.BUTTON_PAUSE_COOLING.id -> {
                if (emulationState.isPaused) {
                    resumeEmulationFromUi()
                } else {
                    pauseEmulationAndCaptureFrame()
                }
            }
            OverlayControl.BUTTON_HIDE_HUD.id -> {
                val current = BooleanSetting.SHOW_PERFORMANCE_OVERLAY.getBoolean()
                BooleanSetting.SHOW_PERFORMANCE_OVERLAY.setBoolean(!current)
                NativeConfig.saveGlobalConfig()
            }
            OverlayControl.BUTTON_GYRO_TOGGLE.id -> {
                val motion = !BooleanSetting.USE_DEVICE_SENSORS.getBoolean()
                BooleanSetting.USE_DEVICE_SENSORS.setBoolean(motion)
                NativeConfig.saveGlobalConfig()
                showEdenSnackbar(getString(if (motion) R.string.storm_gyro_on else R.string.storm_gyro_off), true)
            }
            OverlayControl.BUTTON_MOUSE_MODE.id -> {
                val curMode = IntSetting.MOUSE_MODE.getInt()
                val nextMode = if (curMode == 0) 4 else 0
                IntSetting.MOUSE_MODE.setInt(nextMode)
                NativeConfig.saveGlobalConfig()
                val label = getString(if (nextMode != 0) R.string.mouse_mode_joycon2 else R.string.mouse_mode_off)
                showEdenSnackbar("${getString(R.string.mouse_mode)}: $label", true)
            }
            OverlayControl.BUTTON_MACRO_M1.id -> {
                toggleQuickSpeedLimit()
            }
            OverlayControl.BUTTON_GAME_CHAT.id -> {
                (activity as? EmulationActivity)?.displayMultiplayerDialog()
            }
        }
    }

    fun startOverlayAutoHideTimer(seconds: Int) {
        handler.removeCallbacksAndMessages(null)
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()

        handler.postDelayed({
            if (showInputOverlay && isAdded && _binding != null) {
                if (overlayTouchActive) {
                    startOverlayAutoHideTimer(seconds)
                } else {
                    autoHideOverlay()
                }
            }
        }, seconds * 1000L)
    }

    fun handleScreenTap(isLongTap: Boolean) {
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
        if (!showInputOverlay) return

        if (wasInputOverlayAutoHidden || overlayHiddenByPhysicalController) {
            wasInputOverlayAutoHidden = false
            overlayHiddenByPhysicalController = false
            binding.surfaceInputOverlay.visibility = View.VISIBLE
        }

        if (!BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.getBoolean()) return
        val autoHideSeconds = IntSetting.INPUT_OVERLAY_AUTO_HIDE.getInt()
        if (autoHideSeconds > 0) {
            startOverlayAutoHideTimer(autoHideSeconds)
        }
    }

    fun initializeOverlayAutoHide() {
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return

        val autoHideSeconds = IntSetting.INPUT_OVERLAY_AUTO_HIDE.getInt()
        val autoHideEnabled = BooleanSetting.ENABLE_INPUT_OVERLAY_AUTO_HIDE.getBoolean()
        val showInputOverlay = BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()
        if (autoHideEnabled && showInputOverlay) {
            binding.surfaceInputOverlay.visibility = View.VISIBLE
            startOverlayAutoHideTimer(autoHideSeconds)
        }

        binding.surfaceInputOverlay.touchEventListener = { event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                    overlayTouchActive = true
                    handler.removeCallbacksAndMessages(null)
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                    overlayTouchActive = event.pointerCount > 1
                    if (!overlayTouchActive) handleScreenTap(isLongTap = false)
                }
                MotionEvent.ACTION_CANCEL -> {
                    overlayTouchActive = false
                    handleScreenTap(isLongTap = false)
                }
                MotionEvent.ACTION_MOVE -> {
                    overlayTouchActive = true
                }
            }
        }
    }

    fun autoHideOverlay() {
        if (!isAdded || _binding == null) return
        binding.surfaceInputOverlay.visibility = View.INVISIBLE
        wasInputOverlayAutoHidden = true
    }

    fun toggleOverlay(enable: Boolean) {
        if (!isAdded || _binding == null) return
        if (enable == !BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) {
            // Reset controller input flag so controller can hide overlay again
            if (!enable) {
                controllerInputReceived = false
            }
            if (enable) {
                wasInputOverlayAutoHidden = false
                overlayHiddenByPhysicalController = false
            }
            BooleanSetting.SHOW_INPUT_OVERLAY.setBoolean(enable)
            updateQuickOverlayMenuEntry(enable)
            binding.surfaceInputOverlay.visibility = if (enable) View.VISIBLE else View.INVISIBLE
            binding.surfaceInputOverlay.refreshControls()
        }
    }

    fun onControllerInputDetected() {
        if (!BooleanSetting.HIDE_OVERLAY_ON_CONTROLLER_INPUT.getBoolean()) return
        if (!BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) return
        if (controllerInputReceived) return
        controllerInputReceived = true
        autoHideOverlay()
    }

    fun onControllerConnected() {
        onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())
    }

    fun onControllerDisconnected() {
        onPhysicalControllerStateChanged(InputHandler.androidControllers.isNotEmpty())
    }

    fun onPhysicalControllerStateChanged(hasConnectedControllers: Boolean) {
        hasPhysicalControllerConnected = hasConnectedControllers
        controllerInputReceived = false
        if (!isAdded || _binding == null) return
        if (binding.surfaceInputOverlay.isGamelessMode()) return

        if (hasConnectedControllers) {
            if (BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean() &&
                BooleanSetting.HIDE_OVERLAY_ON_CONTROLLER_INPUT.getBoolean()) {
                overlayHiddenByPhysicalController = true
                binding.surfaceInputOverlay.visibility = View.INVISIBLE
            }
            return
        }

        if (overlayHiddenByPhysicalController) {
            overlayHiddenByPhysicalController = false
            if (BooleanSetting.SHOW_INPUT_OVERLAY.getBoolean()) {
                binding.surfaceInputOverlay.visibility = View.VISIBLE
            }
        }
    }

    /** NG-22 / NG-24: Cycles quick input layout for the running title from the side drawer. */
    fun cycleQuickInputLayout(programId: Long): org.yuzu.yuzu_emu.features.input.GamepadPresetEngine.QuickInputLayout {
        val ctx = fragment.requireContext()
        val next = org.yuzu.yuzu_emu.features.input.GamepadPresetEngine.cycleQuickLayout(ctx, programId)
        val showTouch = next == org.yuzu.yuzu_emu.features.input.GamepadPresetEngine.QuickInputLayout.TOUCH
        if (_binding != null) {
            binding.surfaceInputOverlay.visibility = if (showTouch) View.VISIBLE else View.INVISIBLE
        }
        return next
    }
}
