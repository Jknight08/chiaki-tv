// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.touchcontrols

import android.os.Bundle
import android.view.View
import android.widget.CheckBox
import android.widget.ImageButton
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import com.metallic.chiaki.R
import com.metallic.chiaki.databinding.ActivityTouchControlsEditorBinding

/**
 * Standalone (PPSSPP-style) editor for the on-screen touch controls, launched from
 * Ajustes > Diseño de controles. Shows the same overlay as during streaming but on a
 * neutral dark background, with edit mode always active: drag to move, pinch (or the
 * slider) to resize. Also manages the special (combo) buttons: create/remove them and
 * pick their icon and shape. Changes persist to ControlsLayoutStore on release.
 */
class TouchControlsEditorActivity : AppCompatActivity()
{
	private lateinit var binding: ActivityTouchControlsEditorBinding
	private lateinit var store: ControlsLayoutStore

	override fun onCreate(savedInstanceState: Bundle?)
	{
		super.onCreate(savedInstanceState)
		store = ControlsLayoutStore(this)
		binding = ActivityTouchControlsEditorBinding.inflate(layoutInflater)
		setContentView(binding.root)

		binding.editorLayout.initialize(store)

		binding.editorLayout.onSelectionChanged = { id ->
			val scale = id?.let { store.getLayout(it).scale } ?: 1f
			binding.sizeSlider.progress = (scale * 100f).toInt()
		}
		binding.editorLayout.onScaleChanged = { scale ->
			binding.sizeSlider.progress = (scale * 100f).toInt()
		}

		binding.sizeSlider.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener
		{
			override fun onProgressChanged(seekBar: SeekBar, progress: Int, fromUser: Boolean)
			{
				if(!fromUser)
					return
				val id = binding.editorLayout.selectedElementId ?: return
				val view = binding.editorLayout.elementView(id) ?: return
				val scale = (progress / 100f).coerceIn(
					TouchControlsEditorLayout.MIN_SCALE,
					TouchControlsEditorLayout.MAX_SCALE
				)
				view.scaleX = scale
				view.scaleY = scale
				store.setLayout(id, store.getLayout(id).copy(scale = scale))
			}

			override fun onStartTrackingTouch(seekBar: SeekBar) {}
			override fun onStopTrackingTouch(seekBar: SeekBar) {}
		})

		binding.resetButton.setOnClickListener {
			store.resetLayout()
			binding.editorLayout.applyLayouts()
		}

		binding.comboButton.setOnClickListener { showComboSlotPicker() }

		binding.doneButton.setOnClickListener { finish() }
	}

	/** Lists the 4 combo slots; picking one opens the full combo editor (sources + icon + shape). */
	private fun showComboSlotPicker()
	{
		val ctx = this
		val density = resources.displayMetrics.density
		val root = LinearLayout(ctx).apply {
			orientation = LinearLayout.VERTICAL
			setPadding((16 * density).toInt(), (16 * density).toInt(), (16 * density).toInt(), 0)
		}
		root.addView(TextView(ctx).apply {
			text = "Botones especiales: un botón que toca 2 o más a la vez. Elegí un slot para configurarlo."
			setPadding(0, 0, 0, (8 * density).toInt())
		})
		ControlsLayoutStore.comboSlotIds.forEachIndexed { index, slotId ->
			val combo = store.getCombo(slotId)
			val row = LinearLayout(ctx).apply {
				orientation = LinearLayout.HORIZONTAL
				setPadding(0, (8 * density).toInt(), 0, 0)
			}
			val label = TextView(ctx).apply {
				layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
				text = if(combo.sourceIds.isEmpty())
					"Slot ${index + 1}: sin usar"
				else
					"Slot ${index + 1}: " + combo.sourceIds.joinToString(" + ") {
						ControlsLayoutStore.comboSourceLabels[it] ?: it
					}
			}
			val configureButton = android.widget.Button(ctx).apply {
				text = "Configurar"
				setOnClickListener { showComboPickerDialog(slotId) }
			}
			row.addView(label)
			row.addView(configureButton)
			root.addView(row)
		}

		AlertDialog.Builder(this)
			.setTitle("Botones especiales")
			.setView(ScrollView(ctx).apply { addView(root) })
			.setPositiveButton("Cerrar", null)
			.show()
	}

	private fun showComboPickerDialog(slotId: String)
	{
		val ctx = this
		val density = resources.displayMetrics.density
		val currentCombo = store.getCombo(slotId)

		val current = currentCombo.sourceIds.toMutableSet()
		var selectedIcon = currentCombo.icon
		var selectedShape = currentCombo.shape

		val root = LinearLayout(ctx).apply {
			orientation = LinearLayout.VERTICAL
		}

		root.addView(dialogSectionTitle("Botones a combinar"))
		ControlsLayoutStore.comboSourceIds.forEach { id ->
			root.addView(CheckBox(ctx).apply {
				text = ControlsLayoutStore.comboSourceLabels[id] ?: id
				isChecked = current.contains(id)
				setOnCheckedChangeListener { _, isChecked ->
					if(isChecked) current.add(id) else current.remove(id)
				}
			})
		}

		root.addView(dialogSectionTitle("Icono"))
		val iconRow = LinearLayout(ctx).apply { orientation = LinearLayout.HORIZONTAL }
		val iconButtons = mutableListOf<Pair<String, ImageButton>>()
		ComboButtonVisuals.icons.forEach { (key, res) ->
			val btn = ImageButton(ctx).apply {
				layoutParams = LinearLayout.LayoutParams(
					(52 * density).toInt(), (52 * density).toInt()).apply {
					marginEnd = (8 * density).toInt()
				}
				scaleType = android.widget.ImageView.ScaleType.CENTER_INSIDE
				setImageResource(res)
				setOnClickListener {
					selectedIcon = key
					iconButtons.forEach { (k, b) -> b.setBackgroundColor(if(k == selectedIcon) accentColor else 0) }
				}
			}
			iconButtons.add(key to btn)
			iconRow.addView(btn)
		}
		iconButtons.forEach { (k, b) -> b.setBackgroundColor(if(k == selectedIcon) accentColor else 0) }
		root.addView(ScrollView(ctx).apply {
			isHorizontalScrollBarEnabled = true
			scrollBarStyle = View.SCROLLBARS_INSIDE_INSET
			addView(iconRow)
		})

		root.addView(dialogSectionTitle("Forma del botón"))
		val shapeRow = LinearLayout(ctx).apply { orientation = LinearLayout.HORIZONTAL }
		val shapeButtons = mutableListOf<Pair<String, ImageButton>>()
		ComboButtonVisuals.shapes.forEach { (key, res) ->
			val btn = ImageButton(ctx).apply {
				layoutParams = LinearLayout.LayoutParams(
					(52 * density).toInt(), (52 * density).toInt()).apply {
					marginEnd = (8 * density).toInt()
				}
				scaleType = android.widget.ImageView.ScaleType.CENTER_INSIDE
				setImageResource(res)
				setOnClickListener {
					selectedShape = key
					shapeButtons.forEach { (k, b) -> b.setBackgroundColor(if(k == selectedShape) accentColor else 0) }
				}
			}
			shapeButtons.add(key to btn)
			shapeRow.addView(btn)
		}
		shapeButtons.forEach { (k, b) -> b.setBackgroundColor(if(k == selectedShape) accentColor else 0) }
		root.addView(ScrollView(ctx).apply {
			isHorizontalScrollBarEnabled = true
			scrollBarStyle = View.SCROLLBARS_INSIDE_INSET
			addView(shapeRow)
		})

		AlertDialog.Builder(this)
			.setTitle("Configurar combo")
			.setView(ScrollView(ctx).apply { addView(root) })
			.setPositiveButton("Guardar") { _, _ ->
				val selected = ControlsLayoutStore.comboSourceIds.filter { current.contains(it) }
				store.setCombo(slotId, ComboSlot(
					sourceIds = if(selected.size >= 2) selected else emptyList(),
					label = currentCombo.label,
					icon = selectedIcon,
					shape = selectedShape
				))
				binding.editorLayout.applyLayouts()
			}
			.setNeutralButton("Quitar combo") { _, _ ->
				store.setCombo(slotId, ComboSlot())
				binding.editorLayout.applyLayouts()
			}
			.setNegativeButton("Cancelar", null)
			.show()
	}

	private fun dialogSectionTitle(text: String) = TextView(this).apply {
		this.text = text
		textSize = 16f
		setPadding(0, (24 * resources.displayMetrics.density).toInt(), 0, (8 * resources.displayMetrics.density).toInt())
		setTypeface(typeface, android.graphics.Typeface.BOLD)
	}

	private val accentColor: Int
		get() = ContextCompat.getColor(this, R.color.accent)
}