// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.dialogs

import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.RadioGroup
import android.widget.TextView
import android.widget.Toast
import androidx.drawerlayout.widget.DrawerLayout
import com.google.android.material.color.MaterialColors
import com.google.android.material.materialswitch.MaterialSwitch
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.ByteSetting
import org.yuzu.yuzu_emu.features.settings.model.ShortSetting
import org.yuzu.yuzu_emu.fragments.EmulationFragment
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.features.settings.model.AbstractSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractShortSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractIntSetting
import org.yuzu.yuzu_emu.features.settings.model.AbstractByteSetting

class QuickSettings(val emulationFragment: EmulationFragment) {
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
        // Persist configs synchronously before calling applySettings() to prevent async race
        if (currentGame != null) {
            NativeConfig.savePerGameConfig()
            org.yuzu.yuzu_emu.model.GameFixDatabase.markConfigAsUserCustom(currentGame)
        }
        NativeConfig.saveGlobalConfig()
        try {
            NativeLibrary.applySettings()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[QuickSettings] ${err.message ?: "error"}") }
    }

    fun addPerGameConfigStatusIndicator(container: ViewGroup) {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val statusView = inflater.inflate(R.layout.item_quick_settings_status, container, false)

        val statusIcon = statusView.findViewById<android.widget.ImageView>(R.id.status_icon)
        val statusText = statusView.findViewById<TextView>(R.id.status_text)

        statusIcon.setImageResource(R.drawable.ic_settings_outline)
        statusText.text = emulationFragment.getString(R.string.using_per_game_config)
        statusText.setTextColor(
            MaterialColors.getColor(
                statusText,
                com.google.android.material.R.attr.colorPrimary
            )
        )

        container.addView(statusView)
    }

    // settings

    fun addIntSetting(
        name: Int,
        container: ViewGroup,
        setting: IntSetting,
        namesArrayId: Int,
        valuesArrayId: Int,
        onValueChanged: ((Int) -> Unit)? = null
    ): View {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)
        val headerView = itemView.findViewById<ViewGroup>(R.id.setting_header)
        val titleView = itemView.findViewById<TextView>(R.id.setting_title)
        val valueView = itemView.findViewById<TextView>(R.id.setting_value)
        val expandIcon = itemView.findViewById<android.widget.ImageView>(R.id.expand_icon)
        val radioGroup = itemView.findViewById<RadioGroup>(R.id.radio_group)

        titleView.text = YuzuApplication.appContext.getString(name)

        val names = emulationFragment.resources.getStringArray(namesArrayId)
        val values = emulationFragment.resources.getIntArray(valuesArrayId)
        val currentValue = setting.getInt(needsGlobal = false)
        val currentIndex = values.indexOf(currentValue)

        valueView.text = if (currentIndex >= 0) names[currentIndex] else "Default"
        headerView.visibility = View.VISIBLE

        var isExpanded = false
        names.forEachIndexed { index, optionName ->
            val radioButton = com.google.android.material.radiobutton.MaterialRadioButton(emulationFragment.requireContext())
            radioButton.text = optionName
            radioButton.id = View.generateViewId()
            radioButton.isFocusable = false
            radioButton.isFocusableInTouchMode = false
            radioButton.isChecked = index == currentIndex
            radioButton.setPadding(16, 8, 16, 8)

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
                expandIcon.animate().rotation(180f).setDuration(200).start()
            } else {
                radioGroup.visibility = View.GONE
                expandIcon.animate().rotation(0f).setDuration(200).start()
            }
        }

        container.addView(itemView)
        return itemView
    }

    fun addBooleanSetting(
        name: Int,
        container: ViewGroup,
        setting: BooleanSetting,
        onValueChanged: ((Boolean) -> Unit)? = null
    ): View {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val switchContainer = itemView.findViewById<ViewGroup>(R.id.switch_container)
        val titleView = itemView.findViewById<TextView>(R.id.switch_title)
        val switchView = itemView.findViewById<com.google.android.material.materialswitch.MaterialSwitch>(R.id.setting_switch)

        titleView.text = YuzuApplication.appContext.getString(name)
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
        callback: (Boolean) -> Unit
    ): MaterialSwitch? {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val switchContainer = itemView.findViewById<ViewGroup>(R.id.switch_container)
        val titleView = itemView.findViewById<TextView>(R.id.switch_title)
        val switchView = itemView.findViewById<MaterialSwitch>(R.id.setting_switch)

        titleView.text = YuzuApplication.appContext.getString(name)
        switchContainer.visibility = View.VISIBLE

        switchView.isChecked = isChecked
        switchView.isEnabled = isEnabled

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
        onValueChanged: ((Int) -> Unit)? = null
    ): View {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_menu, container, false)

        val sliderContainer = itemView.findViewById<ViewGroup>(R.id.slider_container)
        val titleView = itemView.findViewById<TextView>(R.id.slider_title)
        val valueDisplay = itemView.findViewById<TextView>(R.id.slider_value_display)
        val slider = itemView.findViewById<com.google.android.material.slider.Slider>(R.id.setting_slider)

        titleView.text = YuzuApplication.appContext.getString(name)
        sliderContainer.visibility = View.VISIBLE

        slider.valueFrom = minValue.toFloat()
        slider.valueTo = maxValue.toFloat()
        slider.stepSize = 1f
        val currentValue = when (setting) {
            is AbstractShortSetting -> setting.getShort(needsGlobal = false).toInt()
            is AbstractIntSetting -> setting.getInt(needsGlobal = false)
            is AbstractByteSetting -> setting.getByte(needsGlobal = false).toUByte().toInt()
            else -> 0
        }
        slider.value = currentValue.toFloat().coerceIn(minValue.toFloat(), maxValue.toFloat())

        val displayValue = "${slider.value.toInt()}$units"
        valueDisplay.text = displayValue

        slider.addOnChangeListener { _, value, changed ->
            if (changed) {
                ensureCustomConfigLoaded()
                if (NativeConfig.isPerGameConfigLoaded()) {
                    setting.global = false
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

        slider.addOnSliderTouchListener(object : com.google.android.material.slider.Slider.OnSliderTouchListener {
            override fun onStartTrackingTouch(slider: com.google.android.material.slider.Slider) {
                ensureCustomConfigLoaded()
            }

            override fun onStopTrackingTouch(slider: com.google.android.material.slider.Slider) {
                saveSettings()
            }
        })

        slider.setOnTouchListener { _, event ->
            val drawer = emulationFragment.view?.findViewById<DrawerLayout>(R.id.drawer_layout)
            when (event.action) {
                MotionEvent.ACTION_DOWN -> {
                    drawer?.requestDisallowInterceptTouchEvent(true)
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    drawer?.requestDisallowInterceptTouchEvent(false)
                }
            }
            false
        }

        container.addView(itemView)
        return itemView
    }

    fun addDivider(container: ViewGroup) {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val dividerView = inflater.inflate(R.layout.item_quick_settings_divider, container, false)
        container.addView(dividerView)
    }

    fun addButton(
        title: Int,
        icon: Int,
        container: ViewGroup,
        onClick: () -> Unit
    ) {
        val inflater = LayoutInflater.from(emulationFragment.requireContext())
        val itemView = inflater.inflate(R.layout.item_quick_settings_button, container, false)
        val btn = itemView.findViewById<com.google.android.material.button.MaterialButton>(R.id.quick_settings_btn)
        btn.setText(title)
        btn.setIconResource(icon)
        btn.setOnClickListener { onClick() }
        container.addView(itemView)
    }
}
