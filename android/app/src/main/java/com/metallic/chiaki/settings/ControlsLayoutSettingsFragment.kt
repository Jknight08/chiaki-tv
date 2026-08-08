// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.settings

import android.content.res.Resources
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import androidx.appcompat.app.AlertDialog
import androidx.fragment.app.Fragment
import com.metallic.chiaki.R
import com.metallic.chiaki.touchcontrols.ComboSlot
import com.metallic.chiaki.touchcontrols.ControlsLayoutStore

/**
 * Custom (non-Preference-framework) settings screen: toggle edit mode, show/hide individual
 * on-screen controls, and configure up to 4 combo buttons. Built programmatically instead of
 * from an XML layout/Preference tree since its content is data-driven (element/combo lists
 * come from ControlsLayoutStore, not a fixed set of rows).
 */
class ControlsLayoutSettingsFragment : Fragment(), TitleFragment
{
	private lateinit var store: ControlsLayoutStore

	override fun getTitle(resources: Resources): String = "Diseño de controles"

	override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View
	{
		store = ControlsLayoutStore(requireContext())
		val ctx = requireContext()
		val pad = (16 * resources.displayMetrics.density).toInt()

		val root = LinearLayout(ctx).apply {
			orientation = LinearLayout.VERTICAL
			setPadding(pad, pad, pad, pad)
		}

		root.addView(sectionTitle("Modo edición"))
		root.addView(TextView(ctx).apply {
			text = "Activá esto, volvé al stream (o a una sesión activa) y arrastrá cualquier " +
				"botón, stick, D-Pad o touchpad para moverlo. Apagalo cuando termines."
			setPadding(0, 0, 0, pad / 2)
		})
		root.addView(Switch(ctx).apply {
			isChecked = store.editModeEnabled
			text = "Modo edición activo"
			setOnCheckedChangeListener { _, checked -> store.editModeEnabled = checked }
		})
		root.addView(Button(ctx).apply {
			text = "Restablecer posiciones"
			setOnClickListener {
				store.resetLayout()
				android.widget.Toast.makeText(ctx, "Posiciones restablecidas", android.widget.Toast.LENGTH_SHORT).show()
			}
		})

		root.addView(sectionTitle("Mostrar / ocultar"))
		ControlsLayoutStore.mappableElements.forEach { (id, label) ->
			root.addView(CheckBox(ctx).apply {
				text = label
				isChecked = store.getLayout(id).visible
				setOnCheckedChangeListener { _, checked ->
					store.setLayout(id, store.getLayout(id).copy(visible = checked))
				}
			})
		}

		root.addView(sectionTitle("Botones combo"))
		root.addView(TextView(ctx).apply {
			text = "Combiná 2 o más botones reales en uno solo. Se agregan al layout como un " +
				"botón más: activá modo edición para acomodarlos."
			setPadding(0, 0, 0, pad / 2)
		})
		ControlsLayoutStore.comboSlotIds.forEachIndexed { index, slotId ->
			root.addView(comboSlotRow(ctx, slotId, index + 1))
		}

		return ScrollView(ctx).apply { addView(root) }
	}

	private fun sectionTitle(text: String) = TextView(requireContext()).apply {
		this.text = text
		textSize = 16f
		setPadding(0, (24 * resources.displayMetrics.density).toInt(), 0, (8 * resources.displayMetrics.density).toInt())
		setTypeface(typeface, android.graphics.Typeface.BOLD)
	}

	private fun comboSlotRow(ctx: android.content.Context, slotId: String, slotNumber: Int): View
	{
		val row = LinearLayout(ctx).apply {
			orientation = LinearLayout.HORIZONTAL
			setPadding(0, (8 * resources.displayMetrics.density).toInt(), 0, 0)
		}
		val label = TextView(ctx).apply {
			layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
			updateComboLabel(this, slotId, slotNumber)
		}
		val configureButton = Button(ctx).apply {
			text = "Configurar"
			setOnClickListener { showComboPickerDialog(slotId) { updateComboLabel(label, slotId, slotNumber) } }
		}
		row.addView(label)
		row.addView(configureButton)
		return row
	}

	private fun updateComboLabel(view: TextView, slotId: String, slotNumber: Int)
	{
		val combo = store.getCombo(slotId)
		view.text = if(combo.sourceIds.isEmpty())
			"Combo $slotNumber: sin usar"
		else
			"Combo $slotNumber: " + combo.sourceIds.joinToString(" + ") {
				ControlsLayoutStore.comboSourceLabels[it] ?: it
			}
	}

	private fun showComboPickerDialog(slotId: String, onSaved: () -> Unit)
	{
		val ids = ControlsLayoutStore.comboSourceIds
		val labels = ids.map { ControlsLayoutStore.comboSourceLabels[it] ?: it }.toTypedArray()
		val current = store.getCombo(slotId).sourceIds.toMutableSet()
		val checked = ids.map { current.contains(it) }.toBooleanArray()

		AlertDialog.Builder(requireContext())
			.setTitle("Elegí 2 o más botones")
			.setMultiChoiceItems(labels, checked) { _, which, isChecked ->
				if(isChecked) current.add(ids[which]) else current.remove(ids[which])
			}
			.setPositiveButton("Guardar") { _, _ ->
				val selected = ids.filter { current.contains(it) }
				store.setCombo(slotId, ComboSlot(sourceIds = if(selected.size >= 2) selected else emptyList()))
				onSaved()
			}
			.setNeutralButton("Quitar combo") { _, _ ->
				store.setCombo(slotId, ComboSlot())
				onSaved()
			}
			.setNegativeButton("Cancelar", null)
			.show()
	}
}
