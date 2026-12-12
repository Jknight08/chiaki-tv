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
import android.widget.TextView
import androidx.fragment.app.Fragment
import com.metallic.chiaki.touchcontrols.ControlsLayoutStore
import com.metallic.chiaki.touchcontrols.TouchControlsEditorActivity

/**
 * Custom (non-Preference-framework) settings screen: entry point to the touch-controls
 * editor (move/resize/combos) plus show/hide individual on-screen controls. Built
 * programmatically instead of from an XML layout/Preference tree since its content is
 * data-driven (the element list comes from ControlsLayoutStore, not a fixed set of rows).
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

		root.addView(Button(ctx).apply {
			text = "Editar botones en pantalla táctil"
			setOnClickListener {
				startActivity(android.content.Intent(ctx, TouchControlsEditorActivity::class.java))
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

		return ScrollView(ctx).apply { addView(root) }
	}

	private fun sectionTitle(text: String) = TextView(requireContext()).apply {
		this.text = text
		textSize = 16f
		setPadding(0, (24 * resources.displayMetrics.density).toInt(), 0, (8 * resources.displayMetrics.density).toInt())
		setTypeface(typeface, android.graphics.Typeface.BOLD)
	}
}
