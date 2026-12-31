// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.settings.ui

import android.view.KeyEvent

import android.app.Dialog
import android.content.DialogInterface
import android.os.Bundle
import android.text.Editable
import android.text.TextWatcher
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.view.MotionEvent
import android.os.Handler
import android.os.Looper
import androidx.appcompat.app.AlertDialog
import androidx.core.view.isVisible
import androidx.fragment.app.DialogFragment
import androidx.fragment.app.activityViewModels
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import android.content.res.ColorStateList
import android.util.TypedValue
import com.google.android.material.color.MaterialColors
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import com.google.android.material.slider.Slider
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.databinding.DialogEditTextBinding
import org.yuzu.yuzu_emu.databinding.DialogListBinding
import org.yuzu.yuzu_emu.databinding.DialogSingleChoiceItemBinding
import org.yuzu.yuzu_emu.databinding.DialogSliderBinding
import org.yuzu.yuzu_emu.databinding.DialogSpinboxBinding
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.input.model.AnalogDirection
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.IntSetting
import org.yuzu.yuzu_emu.features.settings.model.view.AnalogInputSetting
import org.yuzu.yuzu_emu.features.settings.model.view.ButtonInputSetting
import org.yuzu.yuzu_emu.features.settings.model.view.IntSingleChoiceSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SettingsItem
import org.yuzu.yuzu_emu.features.settings.model.view.SingleChoiceSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SliderSetting
import org.yuzu.yuzu_emu.features.settings.model.view.SpinBoxSetting
import org.yuzu.yuzu_emu.features.settings.model.view.StringInputSetting
import org.yuzu.yuzu_emu.features.settings.model.view.StringSingleChoiceSetting
import org.yuzu.yuzu_emu.utils.ParamPackage
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.utils.collect

class SettingsDialogFragment : DialogFragment(), DialogInterface.OnClickListener {
    private var type = 0
    private var position = 0

    private var defaultCancelListener =
        DialogInterface.OnClickListener { _: DialogInterface?, _: Int -> closeDialog() }

    private val settingsViewModel: SettingsViewModel by activityViewModels()

    private lateinit var sliderBinding: DialogSliderBinding
    private lateinit var stringInputBinding: DialogEditTextBinding
    private lateinit var spinboxBinding: DialogSpinboxBinding

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setStyle(STYLE_NORMAL, org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedStaticThemeColor())
        type = requireArguments().getInt(TYPE)
        position = requireArguments().getInt(POSITION)

        if (settingsViewModel.clickedItem == null) dismiss()
    }

    override fun onStart() {
        super.onStart()
        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
                dismissAllowingStateLoss()
                true
            } else {
                false
            }
        }
        (dialog as? androidx.appcompat.app.AlertDialog)?.listView?.apply {
            isSmoothScrollbarEnabled = false
            isScrollbarFadingEnabled = false
            overScrollMode = android.view.View.OVER_SCROLL_NEVER
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.M) {
                setScrollIndicators(0, android.view.View.SCROLL_INDICATOR_TOP or android.view.View.SCROLL_INDICATOR_BOTTOM)
            }
        }
        dialog?.let { d ->
            d.findViewById<android.view.View>(androidx.appcompat.R.id.scrollIndicatorUp)?.visibility = android.view.View.GONE
            d.findViewById<android.view.View>(androidx.appcompat.R.id.scrollIndicatorDown)?.visibility = android.view.View.GONE
        }
        dialog?.window?.let { window ->
            org.yuzu.yuzu_emu.utils.ThemeHelper.applySystemBarsTheme(window, requireContext())
        }
    }

    override fun onDismiss(dialog: DialogInterface) {
        super.onDismiss(dialog)
        activity?.let { org.yuzu.yuzu_emu.utils.ThemeHelper.applySystemBarsTheme(it.window, it) }
    }

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val themedContext = androidx.appcompat.view.ContextThemeWrapper(
            requireContext(),
            org.yuzu.yuzu_emu.utils.ThemeHelper.getSelectedStaticThemeColor()
        )
        return when (type) {
            TYPE_RESET_SETTING -> {
                EdenMaterialDialog.builder(themedContext)
                    .setMessage(R.string.reset_setting_confirmation)
                    .setPositiveButton(android.R.string.ok) { _: DialogInterface, _: Int ->
                        val item = settingsViewModel.clickedItem ?: return@setPositiveButton
                        clearDialogState()
                        when (item) {
                            is AnalogInputSetting -> {
                                val stickParam = NativeInput.getStickParam(
                                    item.playerIndex,
                                    item.nativeAnalog
                                )
                                if (stickParam.get("engine", "") == "analog_from_button") {
                                    when (item.analogDirection) {
                                        AnalogDirection.Up -> stickParam.erase("up")
                                        AnalogDirection.Down -> stickParam.erase("down")
                                        AnalogDirection.Left -> stickParam.erase("left")
                                        AnalogDirection.Right -> stickParam.erase("right")
                                    }
                                    NativeInput.setStickParam(
                                        item.playerIndex,
                                        item.nativeAnalog,
                                        stickParam
                                    )
                                    settingsViewModel.setAdapterItemChanged(position)
                                } else {
                                    NativeInput.setStickParam(
                                        item.playerIndex,
                                        item.nativeAnalog,
                                        ParamPackage()
                                    )
                                    settingsViewModel.setDatasetChanged(true)
                                }
                            }

                            is ButtonInputSetting -> {
                                NativeInput.setButtonParam(
                                    item.playerIndex,
                                    item.nativeButton,
                                    ParamPackage()
                                )
                                settingsViewModel.setAdapterItemChanged(position)
                            }

                            else -> {
                                item.setting.reset()
                                if (NativeConfig.isPerGameConfigLoaded()) {
                                    NativeConfig.savePerGameConfig()
                                    NativeLibrary.applySettings()
                                } else {
                                    NativeConfig.saveGlobalConfig()
                                    NativeLibrary.applySettings()
                                }
                                settingsViewModel.setAdapterItemChanged(position)
                            }
                        }
                    }
                    .setNegativeButton(android.R.string.cancel) { _: DialogInterface, _: Int ->
                        clearDialogState()
                    }
                    .setOnCancelListener {
                        clearDialogState()
                    }
                    .create()
            }

            SettingsItem.TYPE_SINGLE_CHOICE -> {
                val item = settingsViewModel.clickedItem as SingleChoiceSetting
                val value = getSelectionForSingleChoiceValue(item)
                val choicesId = if (item.setting == IntSetting.RENDERER_RESOLUTION) {
                    if (BooleanSetting.USE_DOCKED_MODE.getBoolean()) {
                        R.array.rendererResolutionNamesDocked
                    } else {
                        R.array.rendererResolutionNamesHandheld
                    }
                } else {
                    item.choicesId
                }
                val choices = themedContext.resources.getStringArray(choicesId)
                createSingleChoiceDialog(themedContext, item.title, choices, value)
            }

            SettingsItem.TYPE_SLIDER -> {
                sliderBinding = DialogSliderBinding.inflate(LayoutInflater.from(themedContext))
                val item = settingsViewModel.clickedItem as SliderSetting

                settingsViewModel.setSliderTextValue(item.getSelectedValue().toFloat(), item.units)
                sliderBinding.slider.apply {
                    stepSize = 1.0f
                    valueFrom = item.min.toFloat()
                    valueTo = item.max.toFloat()
                    value = settingsViewModel.sliderProgress.value.toFloat()
                    addOnChangeListener { _: Slider, value: Float, _: Boolean ->
                        settingsViewModel.setSliderTextValue(value, item.units)
                    }
                }
                settingsViewModel.sliderTextValue.collect(this) {
                    sliderBinding.textValue.text = it
                }
                settingsViewModel.sliderProgress.collect(this) {
                    sliderBinding.slider.value = it.toFloat()
                }

                EdenMaterialDialog.builder(themedContext)
                    .setTitle(item.title)
                    .setView(sliderBinding.root)
                    .setPositiveButton(android.R.string.ok, this)
                    .setNegativeButton(android.R.string.cancel, defaultCancelListener)
                    .create()
            }

            SettingsItem.TYPE_SPINBOX -> {
                spinboxBinding = DialogSpinboxBinding.inflate(LayoutInflater.from(themedContext))
                val item = settingsViewModel.clickedItem as SpinBoxSetting

                val currentValue = item.getSelectedValue()
                spinboxBinding.editValue.setText(currentValue.toString())
                spinboxBinding.textInputLayout.hint = getString(item.valueHint)

                val dialog = EdenMaterialDialog.builder(themedContext)
                    .setTitle(item.title)
                    .setView(spinboxBinding.root)
                    .setPositiveButton(android.R.string.ok, this)
                    .setNegativeButton(android.R.string.cancel, defaultCancelListener)
                    .create()

                val updateButtonState = { enabled: Boolean ->
                    dialog.setOnShowListener { dialogInterface ->
                        (dialogInterface as AlertDialog).getButton(DialogInterface.BUTTON_POSITIVE)?.isEnabled = enabled
                    }
                    if (dialog.isShowing) {
                        dialog.getButton(DialogInterface.BUTTON_POSITIVE)?.isEnabled = enabled
                    }
                }

                val updateValidity = { value: Int ->
                    val isValid = value in item.min..item.max
                    if (isValid) {
                        spinboxBinding.textInputLayout.error = null
                    } else {
                        spinboxBinding.textInputLayout.error = getString(
                            if (value < item.min) R.string.value_too_low else R.string.value_too_high,
                            if (value < item.min) item.min else item.max
                        )
                    }
                    updateButtonState(isValid)
                }

                fun attachRepeat(button: View, delta: Int) {
                    val handler = Handler(Looper.getMainLooper())
                    var runnable: Runnable? = null
                    val initialDelay = 400L
                    val minDelay = 40L
                    val accelerationFactor = 0.75f

                    button.setOnTouchListener { v, event ->
                        when (event.action) {
                            MotionEvent.ACTION_DOWN -> {
                                val current = spinboxBinding.editValue.text.toString().toIntOrNull() ?: currentValue
                                val newValue = (current + delta)
                                spinboxBinding.editValue.setText(newValue.toString())
                                updateValidity(newValue)

                                var delay = initialDelay
                                runnable = object : Runnable {
                                    override fun run() {
                                        val curr = spinboxBinding.editValue.text.toString().toIntOrNull() ?: currentValue
                                        val next = curr + delta
                                        spinboxBinding.editValue.setText(next.toString())
                                        updateValidity(next)
                                        // accelerate
                                        delay = (delay * accelerationFactor).toLong().coerceAtLeast(minDelay)
                                        handler.postDelayed(this, delay)
                                    }
                                }
                                handler.postDelayed(runnable!!, initialDelay)
                                true
                            }

                            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                                if (runnable != null) {
                                    handler.removeCallbacks(runnable!!)
                                    runnable = null
                                }
                                v.performClick()
                                true
                            }

                            else -> false
                        }
                    }
                }

                attachRepeat(spinboxBinding.buttonDecrement, -1)
                attachRepeat(spinboxBinding.buttonIncrement, 1)

                spinboxBinding.editValue.addTextChangedListener(object : TextWatcher {
                    override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                    override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                    override fun afterTextChanged(s: Editable?) {
                        val value = s.toString().toIntOrNull()
                        if (value != null) {
                            updateValidity(value)
                        } else {
                            spinboxBinding.textInputLayout.error = getString(R.string.invalid_value)
                            updateButtonState(false)
                        }
                    }
                })

                updateValidity(currentValue)

                dialog
            }

            SettingsItem.TYPE_STRING_INPUT -> {
                stringInputBinding = DialogEditTextBinding.inflate(LayoutInflater.from(themedContext))
                val item = settingsViewModel.clickedItem as StringInputSetting
                stringInputBinding.editText.setText(item.getSelectedValue())

                if (item.setting == StringSetting.PROGRAM_ARGS) {
                    stringInputBinding.textInputHelper.setText(R.string.program_args_description)
                    stringInputBinding.textInputHelper.visibility = View.VISIBLE
                    stringInputBinding.editTextLayout.hint = "--verbose -noglsl"
                    stringInputBinding.chipGroupPresets.visibility = View.VISIBLE
                    stringInputBinding.chipGroupPresets.removeAllViews()

                    val presets = listOf("--verbose", "-noglsl", "--safe-mode")
                    for (preset in presets) {
                        val chip = com.google.android.material.chip.Chip(themedContext).apply {
                            text = preset
                            isCheckable = false
                            isClickable = true
                            isFocusable = true
                            chipStrokeWidth = TypedValue.applyDimension(
                                TypedValue.COMPLEX_UNIT_DIP,
                                1f,
                                resources.displayMetrics
                            )
                            chipStrokeColor = ColorStateList.valueOf(
                                MaterialColors.getColor(this, com.google.android.material.R.attr.colorOutline)
                            )
                            chipBackgroundColor = ColorStateList.valueOf(
                                MaterialColors.getColor(this, com.google.android.material.R.attr.colorSurfaceVariant)
                            )
                            setTextColor(
                                MaterialColors.getColor(this, com.google.android.material.R.attr.colorPrimary)
                            )
                            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
                            setOnClickListener {
                                val currentText = stringInputBinding.editText.text?.toString() ?: ""
                                val tokens = currentText.split(" ").filter { it.isNotBlank() }.toMutableList()
                                if (tokens.contains(preset)) {
                                    tokens.remove(preset)
                                } else {
                                    tokens.add(preset)
                                }
                                stringInputBinding.editText.setText(tokens.joinToString(" "))
                                stringInputBinding.editText.setSelection(stringInputBinding.editText.text?.length ?: 0)
                            }
                        }
                        stringInputBinding.chipGroupPresets.addView(chip)
                    }
                } else if (item.descriptionId != 0) {
                    stringInputBinding.textInputHelper.setText(item.descriptionId)
                    stringInputBinding.textInputHelper.visibility = View.VISIBLE
                } else if (item.descriptionString.isNotBlank()) {
                    stringInputBinding.textInputHelper.text = item.descriptionString
                    stringInputBinding.textInputHelper.visibility = View.VISIBLE
                }

                val onGenerate = item.onGenerate
                stringInputBinding.generate.isVisible = onGenerate != null

                if (onGenerate != null) {
                    stringInputBinding.generate.setOnClickListener {
                        stringInputBinding.editText.setText(onGenerate())
                    }
                }

                val validator = item.validator

                if (validator != null) {
                    val watcher = object : TextWatcher {
                        override fun beforeTextChanged(
                            s: CharSequence?,
                            start: Int,
                            count: Int,
                            after: Int
                        ) {
                        }

                        override fun onTextChanged(
                            s: CharSequence?,
                            start: Int,
                            before: Int,
                            count: Int
                        ) {
                        }

                        override fun afterTextChanged(s: Editable?) {
                            val isValid = validator(s.toString())
                            stringInputBinding.editTextLayout.isErrorEnabled = !isValid
                            stringInputBinding.editTextLayout.error = if (isValid) {
                                null
                            } else {
                                requireContext().getString(
                                    item.errorId
                                )
                            }
                        }
                    }

                    stringInputBinding.editText.addTextChangedListener(watcher)
                    watcher.afterTextChanged(stringInputBinding.editText.text)
                }

                EdenMaterialDialog.builder(themedContext)
                    .setTitle(item.title)
                    .setView(stringInputBinding.root)
                    .setPositiveButton(android.R.string.ok, this)
                    .setNegativeButton(android.R.string.cancel, defaultCancelListener)
                    .create()
            }

            SettingsItem.TYPE_STRING_SINGLE_CHOICE -> {
                val item = settingsViewModel.clickedItem as StringSingleChoiceSetting
                createSingleChoiceDialog(themedContext, item.title, item.choices, item.selectedValueIndex)
            }

            SettingsItem.TYPE_INT_SINGLE_CHOICE -> {
                val item = settingsViewModel.clickedItem as IntSingleChoiceSetting
                createSingleChoiceDialog(themedContext, item.title, item.choices, item.selectedValueIndex)
            }

            else -> super.onCreateDialog(savedInstanceState)
        }
    }

    override fun onClick(dialog: DialogInterface, which: Int) {
        when (settingsViewModel.clickedItem) {
            is SingleChoiceSetting -> {
                val scSetting = settingsViewModel.clickedItem as SingleChoiceSetting
                if (NativeConfig.isPerGameConfigLoaded()) {
                    scSetting.setting.global = false
                }
                val value = getValueForSingleChoiceSelection(scSetting, which)

                if (scSetting.setting.key == IntSetting.MEMORY_LAYOUT.key && (value == 3 || value == 4)) {
                    val actManager = requireContext().getSystemService(android.content.Context.ACTIVITY_SERVICE) as? android.app.ActivityManager
                    val memInfo = android.app.ActivityManager.MemoryInfo()
                    var totalRamGb = 16.0
                    if (actManager != null) {
                        actManager.getMemoryInfo(memInfo)
                        totalRamGb = memInfo.totalMem.toDouble() / (1024.0 * 1024.0 * 1024.0)
                    }
                    val minRamGb = if (value == 4) 11.0 else 9.0
                    val msgRes = if (value == 4) R.string.memory_12gb_not_enough_ram else R.string.memory_10gb_not_enough_ram
                    if (totalRamGb < minRamGb) {
                        EdenMaterialDialog.builder(requireContext())
                            .setTitle(R.string.warning)
                            .setMessage(msgRes)
                            .setPositiveButton(android.R.string.ok, null)
                            .show()
                        clearDialogState()
                        dialog.dismiss()
                        return
                    }
                }

                if (value in scSetting.warnChoices) {
                    EdenMaterialDialog.builder(requireContext())
                        .setTitle(R.string.warning)
                        .setMessage(scSetting.warningMessage)
                        .setPositiveButton(R.string.ok, null)
                        .create()
                        .show()
                }
                scSetting.setSelectedValue(value)

                if (scSetting.setting.key == IntSetting.BUTTON_LAYOUT.key) {
                    org.yuzu.yuzu_emu.utils.InputHandler.refreshButtonLayout()
                }

                if (scSetting.setting.key == IntSetting.RENDERER_SCALING_FILTER.key) {
                    if (value == 6) {
                        IntSetting.FSR_SHARPENING_SLIDER.setInt(85)
                    }
                    settingsViewModel.setShouldReloadSettingsList(true)
                } else if (scSetting.setting.key == IntSetting.RENDERER_FRAME_GEN_TARGET_RATE.key) {
                    settingsViewModel.setShouldReloadSettingsList(true)
                }

                if (scSetting.setting.key == "app_language") {
                    YuzuApplication.setAppLocale(value)
                    settingsViewModel.setShouldRecreateForLanguageChange(true)
                    val act = requireActivity()
                    val intent = act.intent
                    act.finish()
                    act.startActivity(intent)
                }
            }

            is StringSingleChoiceSetting -> {
                val scSetting = settingsViewModel.clickedItem as StringSingleChoiceSetting
                val value = scSetting.getValueAt(which)
                scSetting.setSelectedValue(value)
            }

            is IntSingleChoiceSetting -> {
                val scSetting = settingsViewModel.clickedItem as IntSingleChoiceSetting
                val value = scSetting.getValueAt(which)
                scSetting.setSelectedValue(value)
            }

            is SliderSetting -> {
                val sliderSetting = settingsViewModel.clickedItem as SliderSetting
                sliderSetting.setSelectedValue(settingsViewModel.sliderProgress.value)
            }

            is SpinBoxSetting -> {
                val spinBoxSetting = settingsViewModel.clickedItem as SpinBoxSetting
                val value = spinboxBinding.editValue.text.toString().toIntOrNull()
                if (value != null && value in spinBoxSetting.min..spinBoxSetting.max) {
                    spinBoxSetting.setSelectedValue(value)
                }
            }

            is StringInputSetting -> {
                val stringInputSetting = settingsViewModel.clickedItem as StringInputSetting
                stringInputSetting.setSelectedValue(
                    (stringInputBinding.editText.text ?: "").toString()
                )
            }
        }
        closeDialog()
    }

    private fun closeDialog() {
        if (NativeConfig.isPerGameConfigLoaded()) {
            NativeConfig.savePerGameConfig()
            settingsViewModel.game?.let { org.yuzu.yuzu_emu.model.GameFixDatabase.markConfigAsUserCustom(it) }
            NativeLibrary.applySettings()
        } else {
            NativeConfig.saveGlobalConfig()
            NativeLibrary.applySettings()
        }
        settingsViewModel.setAdapterItemChanged(position)
        clearDialogState()
        dismiss()
    }

    private fun createSingleChoiceDialog(
        themedContext: android.content.Context,
        title: String,
        choices: Array<String>,
        selectedIndex: Int
    ): AlertDialog {
        val listBinding = DialogListBinding.inflate(LayoutInflater.from(themedContext))
        val dialog = EdenMaterialDialog.builder(themedContext)
            .setTitle(title)
            .setView(listBinding.root)
            .setNegativeButton(android.R.string.cancel, defaultCancelListener)
            .create()

        val dm = themedContext.resources.displayMetrics
        val isLandscape = themedContext.resources.configuration.orientation ==
            android.content.res.Configuration.ORIENTATION_LANDSCAPE
        val useTwoColumns = isLandscape && choices.size >= 8
        val layoutManager = if (useTwoColumns) {
            androidx.recyclerview.widget.GridLayoutManager(themedContext, 2)
        } else {
            LinearLayoutManager(themedContext)
        }
        listBinding.dialogList.apply {
            this.layoutManager = layoutManager
            setHasFixedSize(true)
            itemAnimator = null
            overScrollMode = View.OVER_SCROLL_NEVER
            adapter = SingleChoiceRecyclerAdapter(choices, selectedIndex) { which ->
                onClick(dialog, which)
            }
            if (selectedIndex in choices.indices && selectedIndex > 0) {
                layoutManager.scrollToPosition(selectedIndex)
            }
        }
        dialog.setOnShowListener {
            org.yuzu.yuzu_emu.utils.StormDesignEngine.applyToDialog(dialog, themedContext)
            if (isLandscape) {
                dialog.window?.setLayout(
                    (dm.widthPixels * 0.86f).toInt().coerceAtMost((560f * dm.density).toInt()),
                    (dm.heightPixels * 0.88f).toInt()
                )
            }
        }
        return dialog
    }

    private class SingleChoiceRecyclerAdapter(
        private val choices: Array<String>,
        private var selectedIndex: Int,
        private val onItemSelected: (Int) -> Unit
    ) : RecyclerView.Adapter<SingleChoiceRecyclerAdapter.ChoiceViewHolder>() {

        class ChoiceViewHolder(val binding: DialogSingleChoiceItemBinding) :
            RecyclerView.ViewHolder(binding.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ChoiceViewHolder {
            val binding = DialogSingleChoiceItemBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )
            return ChoiceViewHolder(binding)
        }

        override fun onBindViewHolder(holder: ChoiceViewHolder, position: Int) {
            holder.binding.title.text = choices[position]
            holder.binding.radioButton.isChecked = position == selectedIndex
            org.yuzu.yuzu_emu.utils.StormDesignEngine.applyToViewTree(holder.binding.root)
            holder.binding.root.setOnClickListener {
                val adapterPos = holder.bindingAdapterPosition
                if (adapterPos != RecyclerView.NO_POSITION) {
                    selectedIndex = adapterPos
                    onItemSelected(adapterPos)
                }
            }
        }

        override fun getItemCount(): Int = choices.size
    }

    private fun clearDialogState() {
        settingsViewModel.clickedItem = null
        settingsViewModel.setSliderProgress(-1f)
    }

    private fun getValueForSingleChoiceSelection(item: SingleChoiceSetting, which: Int): Int {
        val valuesId = item.valuesId
        return if (valuesId > 0) {
            val valuesArray = requireContext().resources.getIntArray(valuesId)
            valuesArray[which]
        } else {
            which
        }
    }

    private fun getSelectionForSingleChoiceValue(item: SingleChoiceSetting): Int {
        val value = item.getSelectedValue()
        val valuesId = item.valuesId
        if (valuesId > 0) {
            val valuesArray = requireContext().resources.getIntArray(valuesId)
            for (index in valuesArray.indices) {
                val current = valuesArray[index]
                if (current == value) {
                    return index
                }
            }
        } else {
            return value
        }
        return -1
    }

    companion object {
        const val TAG = "SettingsDialogFragment"

        const val TYPE_RESET_SETTING = -1

        const val TITLE = "Title"
        const val TYPE = "Type"
        const val POSITION = "Position"

        fun newInstance(
            settingsViewModel: SettingsViewModel,
            clickedItem: SettingsItem,
            type: Int,
            position: Int
        ): SettingsDialogFragment {
            when (type) {
                SettingsItem.TYPE_HEADER,
                SettingsItem.TYPE_SWITCH,
                SettingsItem.TYPE_SUBMENU,
                SettingsItem.TYPE_DATETIME_SETTING,
                SettingsItem.TYPE_RUNNABLE ->
                    throw IllegalArgumentException("[SettingsDialogFragment] Incompatible type!")

                SettingsItem.TYPE_SLIDER -> settingsViewModel.setSliderProgress(
                    (clickedItem as SliderSetting).getSelectedValue().toFloat()
                )
            }
            settingsViewModel.clickedItem = clickedItem

            val args = Bundle()
            args.putInt(TYPE, type)
            args.putInt(POSITION, position)
            val fragment = SettingsDialogFragment()
            fragment.arguments = args
            return fragment
        }
    }
}
