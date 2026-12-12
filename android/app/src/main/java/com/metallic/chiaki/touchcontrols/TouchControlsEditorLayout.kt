// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.touchcontrols

import android.content.Context
import android.util.AttributeSet
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import androidx.constraintlayout.widget.ConstraintLayout
import com.metallic.chiaki.R

/**
 * Editor surface for the on-screen touch controls (PPSSPP-style).
 *
 * Wraps the same [fragment_controls.xml] overlay used during streaming and intercepts
 * every touch (edit mode is always on here), so dragging works even on top of the
 * face-button cluster or any other child that normally consumes touches.
 *
 * Single finger drags the element under the finger; a second finger pinch-scales it
 * around its center. Both gestures persist to [ControlsLayoutStore] on ACTION_UP.
 */
class TouchControlsEditorLayout @JvmOverloads constructor(
	context: Context, attrs: AttributeSet? = null, defStyleAttr: Int = 0
) : ConstraintLayout(context, attrs, defStyleAttr)
{
	private var store: ControlsLayoutStore? = null
	private var elements: Map<String, View> = emptyMap()

	private var selectedId: String? = null
	private var startRawX = 0f
	private var startRawY = 0f
	private var startDx = 0f
	private var startDy = 0f
	private var startScale = 1f
	private var startSpan = 0f

	val selectedElementId: String? get() = selectedId

	var onSelectionChanged: ((String?) -> Unit)? = null
	var onScaleChanged: ((Float) -> Unit)? = null

	private val scaleDetector = ScaleGestureDetector(context, object : ScaleGestureDetector.SimpleOnScaleGestureListener()
	{
		override fun onScaleBegin(detector: ScaleGestureDetector): Boolean
		{
			startSpan = detector.currentSpan
			return true
		}

		override fun onScale(detector: ScaleGestureDetector): Boolean
		{
			if(startSpan <= 0f)
				return false
			val view = selectedId?.let { elements[it] } ?: return false
			val scale = (startScale * detector.currentSpan / startSpan).coerceIn(MIN_SCALE, MAX_SCALE)
			view.scaleX = scale
			view.scaleY = scale
			onScaleChanged?.invoke(scale)
			return true
		}
	})

	/** Wire the store and (re)apply saved layouts. Call after inflation, once the overlay is a child. */
	fun initialize(store: ControlsLayoutStore)
	{
		this.store = store
		elements = buildElements()
		applyLayouts()
	}

	fun elementView(id: String): View? = elements[id]

	fun applyLayouts()
	{
		val store = store ?: return
		elements.forEach { (id, view) ->
			val layout = store.getLayout(id)
			view.translationX = layout.dx
			view.translationY = layout.dy
			view.scaleX = layout.scale
			view.scaleY = layout.scale
			val configuredCombo = id in ControlsLayoutStore.comboSlotIds && store.getCombo(id).sourceIds.isNotEmpty()
			view.visibility = if(layout.visible && (id !in ControlsLayoutStore.comboSlotIds || configuredCombo)) View.VISIBLE else View.GONE
			if(id in ControlsLayoutStore.comboSlotIds && configuredCombo)
				(view as? ButtonView)?.setComboAppearance(store.getCombo(id).icon, store.getCombo(id).shape)
		}
	}

	private fun buildElements(): Map<String, View>
	{
		val result = mutableMapOf<String, View>()
		ControlsLayoutStore.mappableElements.keys.forEach { id ->
			elementResId(id)?.let { resId ->
				findViewById<View>(resId)?.let { result[id] = it }
			}
		}
		ControlsLayoutStore.comboSlotIds.forEach { id ->
			elementResId(id)?.let { resId ->
				findViewById<View>(resId)?.let { result[id] = it }
			}
		}
		return result
	}

	private fun elementResId(id: String): Int? = when(id)
	{
		"dpadView" -> R.id.dpadView
		"faceButtonsLayout" -> R.id.faceButtonsLayout
		"leftAnalogStickView" -> R.id.leftAnalogStickView
		"rightAnalogStickView" -> R.id.rightAnalogStickView
		"touchpadView" -> R.id.touchpadView
		"l1ButtonView" -> R.id.l1ButtonView
		"l2ButtonView" -> R.id.l2ButtonView
		"l3ButtonView" -> R.id.l3ButtonView
		"r1ButtonView" -> R.id.r1ButtonView
		"r2ButtonView" -> R.id.r2ButtonView
		"r3ButtonView" -> R.id.r3ButtonView
		"optionsButtonView" -> R.id.optionsButtonView
		"shareButtonView" -> R.id.shareButtonView
		"psButtonView" -> R.id.psButtonView
		"comboButtonView1" -> R.id.comboButtonView1
		"comboButtonView2" -> R.id.comboButtonView2
		"comboButtonView3" -> R.id.comboButtonView3
		"comboButtonView4" -> R.id.comboButtonView4
		else -> null
	}

	/** Intercept everything so children never consume the touch while editing. */
	override fun onInterceptTouchEvent(ev: MotionEvent): Boolean = true

	override fun onTouchEvent(event: MotionEvent): Boolean
	{
		scaleDetector.onTouchEvent(event)
		when(event.actionMasked)
		{
			MotionEvent.ACTION_DOWN ->
			{
				val id = hitTest(event.x, event.y)
				selectedId = id
				onSelectionChanged?.invoke(id)
				if(id != null)
				{
					val view = elements[id]!!
					startRawX = event.rawX
					startRawY = event.rawY
					startDx = view.translationX
					startDy = view.translationY
					startScale = view.scaleX
				}
			}
			MotionEvent.ACTION_MOVE ->
			{
				val id = selectedId
				if(id != null && !scaleDetector.isInProgress)
				{
					val view = elements[id]!!
					view.translationX = startDx + (event.rawX - startRawX)
					view.translationY = startDy + (event.rawY - startRawY)
				}
			}
			MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL ->
			{
				val id = selectedId
				if(id != null)
				{
					val view = elements[id]!!
					store?.setLayout(id, store!!.getLayout(id).copy(
						dx = view.translationX,
						dy = view.translationY,
						scale = view.scaleX
					))
				}
				// keep the selection after lifting so the size slider keeps a target
			}
		}
		return true
	}

	private fun hitTest(x: Float, y: Float): String?
	{
		var best: String? = null
		var bestDistSq = Float.MAX_VALUE
		elements.forEach { (id, view) ->
			if(view.visibility != View.VISIBLE)
				return@forEach
			val centerX = view.left + view.width / 2f + view.translationX
			val centerY = view.top + view.height / 2f + view.translationY
			val halfW = view.width * view.scaleX / 2f
			val halfH = view.height * view.scaleY / 2f
			if(x in (centerX - halfW)..(centerX + halfW) && y in (centerY - halfH)..(centerY + halfH))
			{
				val dist = (centerX - x) * (centerX - x) + (centerY - y) * (centerY - y)
				if(dist < bestDistSq)
				{
					bestDistSq = dist
					best = id
				}
			}
		}
		return best
	}

	companion object
	{
		const val MIN_SCALE = 0.5f
		const val MAX_SCALE = 3.0f
	}
}