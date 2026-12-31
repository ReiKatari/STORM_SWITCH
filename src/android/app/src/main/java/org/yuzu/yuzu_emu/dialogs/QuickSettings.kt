// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.dialogs

import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Typeface
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.RadioGroup
import android.widget.TextView
import android.widget.Toast
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.widget.ImageViewCompat
import androidx.drawerlayout.widget.DrawerLayout
import com.google.android.material.button.MaterialButton
import com.google.android.material.color.MaterialColors
import com.google.android.material.materialswitch.MaterialSwitch
import com.google.android.material.radiobutton.MaterialRadioButton
import com.google.android.material.slider.Slider
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.AbstractByteSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractIntSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractShortSetting
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.fragments.EmulationFragment
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import kotlin.math.roundToInt

/**
 * Reflection-free hook registry allowing feature modules (Issue #114 Post-Processing
 * Manager and Issue #115 Flush Memory) to bind UI actions and visibility predicates
 * into the in-game drawer and Quick Settings sheet without editing QuickSettings.kt.
 */
object QuickSettingsHooks {
    /**
     * Callback invoked when the user taps "Post-processing effects" in Quick Settings
     * or the left sidebar. When null, EmulationMenuController falls back to the built-in
     * RetroArch shader picker dialog.
     */
    @Volatile
    var onOpenPostProcessingDialog: ((EmulationFragment) -> Unit)? = null

    /**
     * Predicate checked when rendering Quick Settings to decide whether the
     * "Flush memory" button should be visible (bound to BooleanSetting.ENABLE_FLUSH_MEMORY).
     */
    @Volatile
    var isFlushMemoryEnabled: (() -> Boolean)? = null

    /**
     * Callback invoked when the user taps "Flush memory" in Quick Settings
     * (bound to NativeLibrary.flushMemoryCaches()).
     */
    @Volatile
    var onFlushMemory: ((EmulationFragment) -> Unit)? = null
}

class QuickSettings(val emulationFragment: EmulationFragment) {

    data class SegmentOption(
        @StringRes val labelRes: Int,
        @DrawableRes val iconRes: Int = 0,
        val isSelected: Boolean,
        val isEnabled: Boolean = true,
        val onSelect: () -> Unit
    )

    data class QuickAction(
        @StringRes val labelRes: Int,
        @DrawableRes val iconRes: Int,
        val isActive: Boolean = false,
        val isEnabled: Boolean = true,
        val onClick: () -> Unit
    )

    private fun dp(value: Float): Int {
        return (value * emulationFragment.resources.displayMetrics.density).roundToInt()
    }

    private fun resolveColor(view: View, attrRes: Int): Int {
        return MaterialColors.getColor(view, attrRes)
    }

    private fun applySafeWindowInsets(targetView: View) {
        if (targetView.getTag(R.id.quick_settings_container) == true) return
        targetView.setTag(R.id.quick_settings_container, true)
        val baseLeft = targetView.paddingLeft
        val baseTop = targetView.paddingTop
        val baseRight = targetView.paddingRight
        val baseBottom = targetView.paddingBottom
        ViewCompat.setOnApplyWindowInsetsListener(targetView) { v, windowInsets ->
            val safe = windowInsets.getInsets(
                WindowInsetsCompat.Type.navigationBars() or
                    WindowInsetsCompat.Type.displayCutout() or
                    WindowInsetsCompat.Type.statusBars()
            )
            val sheet = v.parent?.parent as? View
            val extraLeft = (safe.left - (sheet?.paddingLeft ?: 0)).coerceAtLeast(0)
            val extraTop = (safe.top - (sheet?.paddingTop ?: 0)).coerceAtLeast(0)
            val extraRight = (safe.right - (sheet?.paddingRight ?: 0)).coerceAtLeast(0)
            val extraBottom = (safe.bottom - (sheet?.paddingBottom ?: 0)).coerceAtLeast(0)
            v.setPadding(
                baseLeft + extraLeft,
                baseTop + extraTop,
                baseRight + extraRight,
                baseBottom + extraBottom
            )
            windowInsets
        }
        ViewCompat.requestApplyInsets(targetView)
    }

    fun ensureCustomConfigLoaded() {
        val currentGame = emulationFragment.game ?: return
        if (!emulationFragment.shouldUseCustom || !NativeConfig.isPerGameConfigLoaded()) {
            emulationFragment.shouldUseCustom = true
            org.yuzu.yuzu_emu.features.settings.utils.SettingsFile.loadCustomConfig(currentGame)
            org.yuzu.yuzu_emu.model.GameFixDatabase.markConfigAsUserCustom(currentGame)
        }
    }

    private fun saveSettings() {
        val currentGame = emulationFragment.game
        if (currentGame != null) {
            NativeConfig.savePerGameConfig()
            org.yuzu.yuzu_emu.model.GameFixDatabase.markConfigAsUserCustom(currentGame)
        }
        NativeConfig.saveGlobalConfig()
        try {
            NativeLibrary.applySettings()
        } catch (err: Exception) {
            Log.warning("[QuickSettings] ${err.message ?: "error"}")
        }
    }

    fun addSectionHeader(
        @StringRes titleRes: Int,
        @DrawableRes iconRes: Int,
        container: ViewGroup
    ): View {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val view = inflater.inflate(R.layout.item_quick_settings_section, container, false)
        val isLand = emulationFragment.resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        if (isLand) {
            view.setPadding(dp(12f), dp(6f), dp(12f), dp(2f))
        }
        val iv = view.findViewById<ImageView>(R.id.section_icon)
        iv.setImageResource(iconRes)
        val isLight = org.yuzu.yuzu_emu.utils.ThemeHelper.isLightTheme()
        val accent = org.yuzu.yuzu_emu.utils.ThemeHelper.getAccentColor()
        val pack = org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedIconPackIndex()
        org.yuzu.yuzu_emu.utils.StormIconPackEngine.applyToImageView(iv, "section_icon", pack, isLight, accent)
        view.findViewById<TextView>(R.id.section_title).setText(titleRes)
        container.addView(view)
        return view
    }

    fun addPerGameConfigStatusIndicator(container: ViewGroup) {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val statusView = inflater.inflate(R.layout.item_quick_settings_status, container, false)
        val statusIcon = statusView.findViewById<ImageView>(R.id.status_icon)
        val statusText = statusView.findViewById<TextView>(R.id.status_text)
        statusIcon.setImageResource(R.drawable.ic_settings_outline)
        statusText.text = emulationFragment.getString(R.string.using_per_game_config)
        container.addView(statusView)
    }

    fun addSegmentedToggleRow(
        @StringRes labelRes: Int? = null,
        @DrawableRes iconRes: Int = 0,
        options: List<SegmentOption>,
        container: ViewGroup
    ): View {
        applySafeWindowInsets(container)
        val ctx = emulationFragment.requireContext()
        val card = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundResource(R.drawable.eden_card_background)
            setPadding(dp(12f), dp(8f), dp(12f), dp(8f))
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                setMargins(dp(12f), dp(3f), dp(12f), dp(3f))
            }
        }

        if (labelRes != null) {
            val headerRow = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = dp(6f) }
            }
            if (iconRes != 0) {
                val iv = ImageView(ctx).apply {
                    setImageResource(iconRes)
                    layoutParams = LinearLayout.LayoutParams(dp(18f), dp(18f)).apply {
                        marginEnd = dp(8f)
                    }
                    ImageViewCompat.setImageTintList(
                        this,
                        ColorStateList.valueOf(
                            resolveColor(this, com.google.android.material.R.attr.colorPrimary)
                        )
                    )
                }
                headerRow.addView(iv)
            }
            val titleTv = TextView(ctx).apply {
                setText(labelRes)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                setTypeface(null, Typeface.BOLD)
                setTextColor(resolveColor(this, com.google.android.material.R.attr.colorOnSurface))
            }
            headerRow.addView(titleTv)
            card.addView(headerRow)
        }

        val btnRow = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }

        val btnViews = mutableListOf<View>()
        options.forEachIndexed { idx, opt ->
            val tile = LinearLayout(ctx).apply {
                id = View.generateViewId()
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER
                minimumHeight = dp(38f)
                setPadding(dp(8f), dp(6f), dp(8f), dp(6f))
                setBackgroundResource(R.drawable.qs_chip_bg)
                isClickable = true
                isFocusable = true
                isSelected = opt.isSelected
                isEnabled = opt.isEnabled
                alpha = if (opt.isEnabled) 1.0f else 0.45f
                layoutParams = LinearLayout.LayoutParams(
                    0,
                    ViewGroup.LayoutParams.WRAP_CONTENT,
                    1f
                ).apply {
                    if (idx > 0) marginStart = dp(6f)
                }
            }

            // DEF-010: Soft translucent active selection keeps icon & text contrast crisp
            val iconColor = resolveColor(
                tile,
                if (opt.isSelected) com.google.android.material.R.attr.colorPrimary
                else com.google.android.material.R.attr.colorOnSurface
            )
            val fgColor = resolveColor(
                tile,
                if (opt.isSelected) com.google.android.material.R.attr.colorOnPrimaryContainer
                else com.google.android.material.R.attr.colorOnSurface
            )

            if (opt.iconRes != 0) {
                val iv = ImageView(ctx).apply {
                    setImageResource(opt.iconRes)
                    layoutParams = LinearLayout.LayoutParams(dp(16f), dp(16f)).apply {
                        marginEnd = dp(6f)
                    }
                    ImageViewCompat.setImageTintList(this, ColorStateList.valueOf(iconColor))
                }
                tile.addView(iv)
            }

            val tv = TextView(ctx).apply {
                setText(opt.labelRes)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                setTypeface(null, Typeface.BOLD)
                setTextColor(fgColor)
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            }
            tile.addView(tv)
            tile.setOnClickListener {
                if (opt.isEnabled) {
                    opt.onSelect()
                }
            }
            btnRow.addView(tile)
            btnViews.add(tile)
        }

        // Link horizontal D-pad focus within the row
        for (i in btnViews.indices) {
            if (i > 0) btnViews[i].nextFocusLeftId = btnViews[i - 1].id
            if (i < btnViews.lastIndex) btnViews[i].nextFocusRightId = btnViews[i + 1].id
        }

        card.addView(btnRow)
        container.addView(card)
        return card
    }

    fun addActionGrid(
        container: ViewGroup,
        actions: List<QuickAction>
    ): View {
        applySafeWindowInsets(container)
        val ctx = emulationFragment.requireContext()
        val columns = 2

        val grid = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                setMargins(dp(10f), dp(2f), dp(10f), dp(4f))
            }
        }

        val rows = actions.chunked(columns)
        rows.forEachIndexed { rowIdx, rowActions ->
            val row = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (rowIdx > 0) topMargin = dp(5f)
                }
            }

            val rowViews = mutableListOf<View>()
            rowActions.forEachIndexed { colIdx, act ->
                val tile = LinearLayout(ctx).apply {
                    id = View.generateViewId()
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    minimumHeight = dp(40f)
                    setPadding(dp(8f), dp(6f), dp(8f), dp(6f))
                    setBackgroundResource(R.drawable.qs_chip_bg)
                    isClickable = true
                    isFocusable = true
                    isSelected = act.isActive
                    isEnabled = act.isEnabled
                    alpha = if (act.isEnabled) 1.0f else 0.45f
                    layoutParams = LinearLayout.LayoutParams(
                        0,
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        1f
                    ).apply {
                        if (colIdx > 0) marginStart = dp(6f)
                    }
                }

                // DEF-010: Soft translucent active selection preserves icon visibility & contrast
                val iconColor = resolveColor(tile, com.google.android.material.R.attr.colorPrimary)
                val textColor = resolveColor(
                    tile,
                    if (act.isActive) com.google.android.material.R.attr.colorOnPrimaryContainer
                    else com.google.android.material.R.attr.colorOnSurface
                )

                val iv = ImageView(ctx).apply {
                    setImageResource(act.iconRes)
                    layoutParams = LinearLayout.LayoutParams(dp(20f), dp(20f)).apply {
                        marginEnd = dp(8f)
                    }
                    ImageViewCompat.setImageTintList(this, ColorStateList.valueOf(iconColor))
                }
                val tv = TextView(ctx).apply {
                    setText(act.labelRes)
                    setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(textColor)
                    maxLines = 2
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LinearLayout.LayoutParams(
                        0,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        1f
                    )
                }

                tile.addView(iv)
                tile.addView(tv)
                tile.setOnClickListener {
                    if (act.isEnabled) {
                        act.onClick()
                    }
                }
                row.addView(tile)
                rowViews.add(tile)
            }

            // Fill remaining empty slots so column widths stay uniform
            val remainder = columns - rowActions.size
            repeat(remainder) {
                row.addView(
                    View(ctx).apply {
                        layoutParams = LinearLayout.LayoutParams(0, 0, 1f).apply {
                            marginStart = dp(6f)
                        }
                    }
                )
            }

            for (i in rowViews.indices) {
                if (i > 0) rowViews[i].nextFocusLeftId = rowViews[i - 1].id
                if (i < rowViews.lastIndex) rowViews[i].nextFocusRightId = rowViews[i + 1].id
            }
            grid.addView(row)
        }

        container.addView(grid)
        return grid
    }

    fun addCollapsibleGroup(
        @StringRes titleRes: Int,
        @DrawableRes iconRes: Int,
        container: ViewGroup,
        initiallyExpanded: Boolean = false,
        populate: (ViewGroup) -> Unit
    ): View {
        applySafeWindowInsets(container)
        val ctx = emulationFragment.requireContext()
        val inflater = LayoutInflater.from(ctx)
        val wrapper = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }

        val headerCard = inflater.inflate(R.layout.item_quick_settings_menu, wrapper, false)
        val headerView = headerCard.findViewById<ViewGroup>(R.id.setting_header)
        val settingIcon = headerCard.findViewById<ImageView>(R.id.setting_icon)
        val titleView = headerCard.findViewById<TextView>(R.id.setting_title)
        val valueView = headerCard.findViewById<TextView>(R.id.setting_value)
        val expandIcon = headerCard.findViewById<ImageView>(R.id.expand_icon)

        headerView.visibility = View.VISIBLE
        headerView.id = View.generateViewId()
        settingIcon.visibility = View.VISIBLE
        settingIcon.setImageResource(iconRes)
        titleView.text = ctx.getString(titleRes)
        valueView.visibility = View.GONE

        val contentContainer = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            visibility = if (initiallyExpanded) View.VISIBLE else View.GONE
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }

        var built = false
        var expanded = initiallyExpanded
        if (initiallyExpanded) {
            populate(contentContainer)
            built = true
            expandIcon.rotation = 180f
        }

        headerView.setOnClickListener {
            expanded = !expanded
            if (expanded && !built) {
                populate(contentContainer)
                built = true
            }
            contentContainer.visibility = if (expanded) View.VISIBLE else View.GONE
            expandIcon.animate().rotation(if (expanded) 180f else 0f).setDuration(180).start()
            wireFocusNavigation(container)
        }

        wrapper.addView(headerCard)
        wrapper.addView(contentContainer)
        container.addView(wrapper)
        return wrapper
    }

    fun addIntSetting(
        name: Int,
        container: ViewGroup,
        setting: IntSetting,
        namesArrayId: Int,
        valuesArrayId: Int,
        @DrawableRes iconRes: Int = 0,
        onValueChanged: ((Int) -> Unit)? = null
    ): View {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)
        val headerView = itemView.findViewById<ViewGroup>(R.id.setting_header)
        val settingIcon = itemView.findViewById<ImageView>(R.id.setting_icon)
        val titleView = itemView.findViewById<TextView>(R.id.setting_title)
        val valueView = itemView.findViewById<TextView>(R.id.setting_value)
        val expandIcon = itemView.findViewById<ImageView>(R.id.expand_icon)
        val radioGroup = itemView.findViewById<RadioGroup>(R.id.radio_group)

        headerView.id = View.generateViewId()
        titleView.text = YuzuApplication.appContext.getString(name)
        if (iconRes != 0) {
            settingIcon.visibility = View.VISIBLE
            settingIcon.setImageResource(iconRes)
        }

        val names = emulationFragment.resources.getStringArray(namesArrayId)
        val values = emulationFragment.resources.getIntArray(valuesArrayId)
        val currentValue = setting.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentValue)

        valueView.text = if (currentIndex >= 0) names[currentIndex] else names.firstOrNull().orEmpty()
        headerView.visibility = View.VISIBLE

        var isExpanded = false
        names.forEachIndexed { index, optionName ->
            val radioButton = MaterialRadioButton(emulationFragment.requireContext()).apply {
                text = optionName
                id = View.generateViewId()
                isFocusable = true
                isFocusableInTouchMode = false
                isChecked = index == currentIndex
                setBackgroundResource(R.drawable.qs_focusable_row_bg)
                setTextColor(resolveColor(this, com.google.android.material.R.attr.colorOnSurface))
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
                setPadding(dp(10f), dp(6f), dp(10f), dp(6f))
                layoutParams = RadioGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                ).apply { topMargin = dp(3f) }
            }

            radioButton.setOnCheckedChangeListener { _, isChecked ->
                if (isChecked) {
                    ensureCustomConfigLoaded()
                    if (NativeConfig.isPerGameConfigLoaded()) {
                        setting.global = false
                    }
                    setting.setInt(values[index])
                    saveSettings()
                    valueView.text = optionName
                    onValueChanged?.invoke(values[index])

                    if (setting == IntSetting.RENDERER_RESOLUTION) {
                        Toast.makeText(
                            emulationFragment.requireContext(),
                            R.string.resolution_change_warning,
                            Toast.LENGTH_LONG
                        ).show()
                    }
                }
            }
            radioGroup.addView(radioButton)
        }

        headerView.setOnClickListener {
            isExpanded = !isExpanded
            if (isExpanded) {
                radioGroup.visibility = View.VISIBLE
                expandIcon.animate().rotation(180f).setDuration(180).start()
            } else {
                radioGroup.visibility = View.GONE
                expandIcon.animate().rotation(0f).setDuration(180).start()
            }
            (container.rootView.findViewById<ViewGroup>(R.id.quick_settings_container) ?: container)
                .let { wireFocusNavigation(it) }
        }

        container.addView(itemView)
        return itemView
    }

    fun addBooleanSetting(
        name: Int,
        container: ViewGroup,
        setting: BooleanSetting,
        @DrawableRes iconRes: Int = 0,
        onValueChanged: ((Boolean) -> Unit)? = null
    ): View {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val switchContainer = itemView.findViewById<ViewGroup>(R.id.switch_container)
        val switchIcon = itemView.findViewById<ImageView>(R.id.switch_icon)
        val titleView = itemView.findViewById<TextView>(R.id.switch_title)
        val switchView = itemView.findViewById<MaterialSwitch>(R.id.setting_switch)

        switchContainer.id = View.generateViewId()
        titleView.text = YuzuApplication.appContext.getString(name)
        if (iconRes != 0) {
            switchIcon.visibility = View.VISIBLE
            switchIcon.setImageResource(iconRes)
        }
        switchContainer.visibility = View.VISIBLE
        switchView.isChecked = setting.getBoolean(needsGlobal = false)

        switchView.setOnCheckedChangeListener { _, isChecked ->
            ensureCustomConfigLoaded()
            if (NativeConfig.isPerGameConfigLoaded()) {
                setting.global = false
            }
            setting.setBoolean(isChecked)
            saveSettings()
            onValueChanged?.invoke(isChecked)
        }

        switchContainer.setOnClickListener {
            switchView.toggle()
        }
        container.addView(itemView)
        return itemView
    }

    fun addCustomToggle(
        name: Int,
        isChecked: Boolean,
        isEnabled: Boolean,
        container: ViewGroup,
        @DrawableRes iconRes: Int = 0,
        callback: (Boolean) -> Unit
    ): MaterialSwitch? {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val switchContainer = itemView.findViewById<ViewGroup>(R.id.switch_container)
        val switchIcon = itemView.findViewById<ImageView>(R.id.switch_icon)
        val titleView = itemView.findViewById<TextView>(R.id.switch_title)
        val switchView = itemView.findViewById<MaterialSwitch>(R.id.setting_switch)

        switchContainer.id = View.generateViewId()
        titleView.text = YuzuApplication.appContext.getString(name)
        if (iconRes != 0) {
            switchIcon.visibility = View.VISIBLE
            switchIcon.setImageResource(iconRes)
        }
        switchContainer.visibility = View.VISIBLE

        switchView.isChecked = isChecked
        switchView.isEnabled = isEnabled
        switchContainer.isEnabled = isEnabled
        switchContainer.alpha = if (isEnabled) 1.0f else 0.5f

        switchView.setOnCheckedChangeListener { _, checked ->
            ensureCustomConfigLoaded()
            callback(checked)
            saveSettings()
        }

        switchContainer.setOnClickListener {
            if (switchView.isEnabled) {
                switchView.toggle()
            }
        }
        container.addView(itemView)
        return switchView
    }

    fun addSliderSetting(
        name: Int,
        container: ViewGroup,
        setting: AbstractSetting,
        minValue: Int = 0,
        maxValue: Int = 100,
        units: String = "",
        perGameScoped: Boolean = true,
        onValueChanged: ((Int) -> Unit)? = null
    ): View {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val sliderContainer = itemView.findViewById<ViewGroup>(R.id.slider_container)
        val titleView = itemView.findViewById<TextView>(R.id.slider_title)
        val valueDisplay = itemView.findViewById<TextView>(R.id.slider_value_display)
        val slider = itemView.findViewById<Slider>(R.id.setting_slider)

        slider.id = View.generateViewId()
        titleView.text = YuzuApplication.appContext.getString(name)
        sliderContainer.visibility = View.VISIBLE

        slider.valueFrom = minValue.toFloat()
        slider.valueTo = maxValue.toFloat()
        slider.stepSize = 1f
        val currentValue = when (setting) {
            is AbstractShortSetting -> setting.getShort(needsGlobal = !perGameScoped).toInt()
            is AbstractIntSetting -> setting.getInt(needsGlobal = !perGameScoped)
            is AbstractByteSetting -> setting.getByte(needsGlobal = !perGameScoped).toUByte().toInt()
            else -> 0
        }
        slider.value = currentValue.toFloat().coerceIn(minValue.toFloat(), maxValue.toFloat())
        valueDisplay.text = "${slider.value.toInt()}$units"

        slider.addOnChangeListener { _, value, changed ->
            if (changed) {
                if (perGameScoped) {
                    ensureCustomConfigLoaded()
                    if (NativeConfig.isPerGameConfigLoaded()) {
                        setting.global = false
                    }
                }
                val intValue = value.toInt()
                when (setting) {
                    is AbstractShortSetting -> setting.setShort(intValue.toShort())
                    is AbstractIntSetting -> setting.setInt(intValue)
                    is AbstractByteSetting -> setting.setByte(intValue.toByte())
                }
                valueDisplay.text = "$intValue$units"
                onValueChanged?.invoke(intValue)
            }
        }

        slider.addOnSliderTouchListener(object : Slider.OnSliderTouchListener {
            override fun onStartTrackingTouch(slider: Slider) {
                if (perGameScoped) {
                    ensureCustomConfigLoaded()
                }
            }

            override fun onStopTrackingTouch(slider: Slider) {
                if (perGameScoped) {
                    saveSettings()
                } else {
                    NativeConfig.saveGlobalConfig()
                }
            }
        })

        slider.setOnTouchListener { _, event ->
            val drawer = emulationFragment.view?.findViewById<DrawerLayout>(R.id.drawer_layout)
            when (event.action) {
                MotionEvent.ACTION_DOWN -> drawer?.requestDisallowInterceptTouchEvent(true)
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL ->
                    drawer?.requestDisallowInterceptTouchEvent(false)
            }
            false
        }

        container.addView(itemView)
        return itemView
    }

    fun addDivider(container: ViewGroup) {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val dividerView = inflater.inflate(R.layout.item_quick_settings_divider, container, false)
        container.addView(dividerView)
    }

    fun addButton(
        title: Int,
        icon: Int,
        container: ViewGroup,
        onClick: () -> Unit
    ): View {
        applySafeWindowInsets(container)
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_button, container, false)
        val btn = itemView.findViewById<MaterialButton>(R.id.quick_settings_btn)
        btn.id = View.generateViewId()
        btn.setText(title)
        btn.setIconResource(icon)
        btn.isFocusable = true
        btn.maxLines = 1
        btn.ellipsize = TextUtils.TruncateAt.END
        val isLand = emulationFragment.resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        if (isLand) {
            btn.minHeight = dp(36f)
            itemView.setPadding(dp(8f), dp(2f), dp(8f), dp(2f))
        }
        val isLight = org.yuzu.yuzu_emu.utils.ThemeHelper.isLightTheme()
        val accent = org.yuzu.yuzu_emu.utils.ThemeHelper.getAccentColor()
        val pack = org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedIconPackIndex()
        org.yuzu.yuzu_emu.utils.StormIconPackEngine.applyToButton(btn, "qs_btn", pack, isLight, accent)
        btn.setOnClickListener { onClick() }
        container.addView(itemView)
        return itemView
    }

    /**
     * Connects all visible focusable views in Quick Settings for deterministic
     * gamepad / D-pad vertical navigation while preserving horizontal links inside rows.
     */
    fun wireFocusNavigation(container: ViewGroup) {
        val focusables = mutableListOf<View>()
        collectVisibleFocusables(container, focusables)
        val closeBtn = container.rootView.findViewById<View>(R.id.quick_settings_close_btn)
        if (closeBtn != null && closeBtn.visibility == View.VISIBLE) {
            if (closeBtn.id == View.NO_ID) closeBtn.id = View.generateViewId()
            focusables.add(0, closeBtn)
        }
        focusables.forEach { v ->
            if (v.id == View.NO_ID) v.id = View.generateViewId()
        }
        for (i in focusables.indices) {
            val cur = focusables[i]
            if (i > 0) cur.nextFocusUpId = focusables[i - 1].id
            if (i < focusables.lastIndex) cur.nextFocusDownId = focusables[i + 1].id
        }
    }

    private fun collectVisibleFocusables(view: View, out: MutableList<View>) {
        if (view.visibility != View.VISIBLE) return
        if (view.isFocusable && view.isEnabled && view !is ViewGroup) {
            out.add(view)
            return
        }
        if (view is ViewGroup) {
            if (view.isFocusable && view.isEnabled &&
                view.descendantFocusability != ViewGroup.FOCUS_BLOCK_DESCENDANTS &&
                (view.id != R.id.quick_settings_container && view.id != R.id.quick_settings_scroll) &&
                view.childCount > 0 && view.isClickable
            ) {
                out.add(view)
                return
            }
            for (i in 0 until view.childCount) {
                collectVisibleFocusables(view.getChildAt(i), out)
            }
        }
    }
}
