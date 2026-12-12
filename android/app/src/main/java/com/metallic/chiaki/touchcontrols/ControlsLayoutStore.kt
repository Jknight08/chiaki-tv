// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.touchcontrols

import android.content.Context
import androidx.preference.PreferenceManager
import org.json.JSONArray
import org.json.JSONObject

data class ButtonLayout(
	val dx: Float = 0f,
	val dy: Float = 0f,
	val scale: Float = 1f,
	val visible: Boolean = true
)

data class ComboSlot(
	val sourceIds: List<String> = emptyList(),
	val label: String = "",
	val icon: String = ComboButtonVisuals.DEFAULT_ICON,
	val shape: String = ComboButtonVisuals.DEFAULT_SHAPE
)

/**
 * Persists per-element drag offsets, visibility and combo-button definitions for the
 * on-screen touch controls. Reuses the same SharedPreferences file as Preferences.kt
 * (PreferenceManager default file) but with its own raw keys, since this data isn't
 * shown as individual labeled rows in the standard preferences screen.
 */
class ControlsLayoutStore(context: Context)
{
	private val prefs = PreferenceManager.getDefaultSharedPreferences(context)

	fun getLayout(viewId: String): ButtonLayout
	{
		val obj = layoutJson().optJSONObject(viewId) ?: return ButtonLayout()
		return ButtonLayout(
			dx = obj.optDouble("dx", 0.0).toFloat(),
			dy = obj.optDouble("dy", 0.0).toFloat(),
			scale = obj.optDouble("scale", 1.0).toFloat(),
			visible = obj.optBoolean("visible", true)
		)
	}

	fun setLayout(viewId: String, layout: ButtonLayout)
	{
		val root = layoutJson()
		root.put(viewId, JSONObject().apply {
			put("dx", layout.dx.toDouble())
			put("dy", layout.dy.toDouble())
			put("scale", layout.scale.toDouble())
			put("visible", layout.visible)
		})
		prefs.edit().putString(KEY_LAYOUT, root.toString()).apply()
	}

	fun resetLayout() = prefs.edit().remove(KEY_LAYOUT).apply()

	fun getCombo(slotId: String): ComboSlot
	{
		val obj = combosJson().optJSONObject(slotId) ?: return ComboSlot()
		val idsArray = obj.optJSONArray("sourceIds")
		val ids = mutableListOf<String>()
		if(idsArray != null)
			for(i in 0 until idsArray.length())
				ids.add(idsArray.getString(i))
		return ComboSlot(
			sourceIds = ids,
			label = obj.optString("label", ""),
			icon = obj.optString("icon", ComboButtonVisuals.DEFAULT_ICON),
			shape = obj.optString("shape", ComboButtonVisuals.DEFAULT_SHAPE)
		)
	}

	fun setCombo(slotId: String, combo: ComboSlot)
	{
		val root = combosJson()
		root.put(slotId, JSONObject().apply {
			put("sourceIds", JSONArray(combo.sourceIds))
			put("label", combo.label)
			put("icon", combo.icon)
			put("shape", combo.shape)
		})
		prefs.edit().putString(KEY_COMBOS, root.toString()).apply()
	}

	private fun layoutJson(): JSONObject =
		try { JSONObject(prefs.getString(KEY_LAYOUT, null) ?: "{}") } catch(e: Exception) { JSONObject() }

	private fun combosJson(): JSONObject =
		try { JSONObject(prefs.getString(KEY_COMBOS, null) ?: "{}") } catch(e: Exception) { JSONObject() }

	companion object
	{
		private const val KEY_LAYOUT = "controls_layout_json"
		private const val KEY_COMBOS = "controls_layout_combos_json"

		// view id -> human label, used by the settings checklist and the combo picker dialog.
		// Order here is also the display order in Settings.
		val mappableElements = linkedMapOf(
			"dpadView" to "D-Pad",
			"faceButtonsLayout" to "Cruz / Círculo / Cuadrado / Triángulo",
			"leftAnalogStickView" to "Stick izquierdo",
			"rightAnalogStickView" to "Stick derecho",
			"touchpadView" to "Touchpad",
			"l1ButtonView" to "L1",
			"l2ButtonView" to "L2",
			"l3ButtonView" to "L3",
			"r1ButtonView" to "R1",
			"r2ButtonView" to "R2",
			"r3ButtonView" to "R3",
			"optionsButtonView" to "Options",
			"shareButtonView" to "Share",
			"psButtonView" to "PS"
		)

		// Subset that can be combined into a combo button (has a direct ControllerState bit
		// or is L2/R2 analog). Excludes dpad/sticks/touchpad/faceButtonsLayout clusters since
		// those aren't single boolean inputs.
		val comboSourceIds = listOf(
			"crossButtonView", "moonButtonView", "pyramidButtonView", "boxButtonView",
			"l1ButtonView", "r1ButtonView", "l2ButtonView", "r2ButtonView",
			"l3ButtonView", "r3ButtonView", "optionsButtonView", "shareButtonView", "psButtonView"
		)
		val comboSourceLabels = linkedMapOf(
			"crossButtonView" to "Cruz", "moonButtonView" to "Círculo",
			"pyramidButtonView" to "Triángulo", "boxButtonView" to "Cuadrado",
			"l1ButtonView" to "L1", "r1ButtonView" to "R1",
			"l2ButtonView" to "L2", "r2ButtonView" to "R2",
			"l3ButtonView" to "L3", "r3ButtonView" to "R3",
			"optionsButtonView" to "Options", "shareButtonView" to "Share", "psButtonView" to "PS"
		)
		val comboSlotIds = listOf("comboButtonView1", "comboButtonView2", "comboButtonView3", "comboButtonView4")
	}
}
