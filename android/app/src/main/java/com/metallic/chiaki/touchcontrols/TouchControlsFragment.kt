// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.touchcontrols

import android.os.Bundle
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import androidx.fragment.app.Fragment
import androidx.lifecycle.LiveData
import androidx.lifecycle.Observer
import com.metallic.chiaki.databinding.FragmentControlsBinding
import com.metallic.chiaki.lib.ControllerState
import io.reactivex.Observable
import io.reactivex.rxkotlin.Observables.combineLatest
import io.reactivex.subjects.BehaviorSubject
import io.reactivex.subjects.Subject

abstract class TouchControlsFragment : Fragment()
{
	protected var ownControllerState = ControllerState()
		set(value)
		{
			val diff = field != value
			field = value
			if(diff)
				ownControllerStateSubject.onNext(ownControllerState)
		}

	protected val ownControllerStateSubject: Subject<ControllerState>
			= BehaviorSubject.create<ControllerState>().also { it.onNext(ownControllerState) }

	// to delay attaching to the touchpadView until it's available
	protected val controllerStateProxy: Subject<Observable<ControllerState>>
			= BehaviorSubject.create<Observable<ControllerState>>().also { it.onNext(ownControllerStateSubject) }
	val controllerState: Observable<ControllerState> get() =
		controllerStateProxy.flatMap { it }

	var onScreenControlsEnabled: LiveData<Boolean>? = null
}

class DefaultTouchControlsFragment : TouchControlsFragment()
{
	private var _binding: FragmentControlsBinding? = null
	private val binding get() = _binding!!

	override fun onCreateView(inflater: LayoutInflater, container: ViewGroup?, savedInstanceState: Bundle?): View =
		FragmentControlsBinding.inflate(inflater, container, false).let {
			_binding = it
			controllerStateProxy.onNext(
				combineLatest(ownControllerStateSubject, binding.touchpadView.controllerState) { a, b -> a or b }
			)
			it.root
		}

	override fun onViewCreated(view: View, savedInstanceState: Bundle?)
	{
		super.onViewCreated(view, savedInstanceState)
		binding.dpadView.stateChangeCallback = this::dpadStateChanged
		binding.crossButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_CROSS)
		binding.moonButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_MOON)
		binding.pyramidButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_PYRAMID)
		binding.boxButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_BOX)
		binding.l1ButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_L1)
		binding.r1ButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_R1)
		binding.l3ButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_L3)
		binding.r3ButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_R3)
		binding.optionsButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_OPTIONS)
		binding.shareButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_SHARE)
		binding.psButtonView.buttonPressedCallback = buttonStateChanged(ControllerState.BUTTON_PS)

		binding.l2ButtonView.buttonPressedCallback = { ownControllerState = ownControllerState.copy().apply { l2State = if(it) 255U else 0U } }
		binding.r2ButtonView.buttonPressedCallback = { ownControllerState = ownControllerState.copy().apply { r2State = if(it) 255U else 0U } }

		val quantizeStick = { f: Float ->
			(Short.MAX_VALUE * f).toInt().toShort()
		}

		binding.leftAnalogStickView.stateChangedCallback = { ownControllerState = ownControllerState.copy().apply {
			leftX = quantizeStick(it.x)
			leftY = quantizeStick(it.y)
		}}

		binding.rightAnalogStickView.stateChangedCallback = { ownControllerState = ownControllerState.copy().apply {
			rightX = quantizeStick(it.x)
			rightY = quantizeStick(it.y)
		}}

		applyLayoutCustomization()
		setupComboSlots()

		onScreenControlsEnabled?.observe(viewLifecycleOwner, Observer {
			view.visibility = if(it) View.VISIBLE else View.GONE
		})
	}

	private fun dpadStateChanged(direction: DPadView.Direction?)
	{
		ownControllerState = ownControllerState.copy().apply {
			buttons = ((buttons
						and ControllerState.BUTTON_DPAD_LEFT.inv()
						and ControllerState.BUTTON_DPAD_RIGHT.inv()
						and ControllerState.BUTTON_DPAD_UP.inv()
						and ControllerState.BUTTON_DPAD_DOWN.inv())
					or when(direction)
					{
						DPadView.Direction.UP -> ControllerState.BUTTON_DPAD_UP
						DPadView.Direction.DOWN -> ControllerState.BUTTON_DPAD_DOWN
						DPadView.Direction.LEFT -> ControllerState.BUTTON_DPAD_LEFT
						DPadView.Direction.RIGHT -> ControllerState.BUTTON_DPAD_RIGHT
						DPadView.Direction.LEFT_UP -> ControllerState.BUTTON_DPAD_LEFT or ControllerState.BUTTON_DPAD_UP
						DPadView.Direction.LEFT_DOWN -> ControllerState.BUTTON_DPAD_LEFT or ControllerState.BUTTON_DPAD_DOWN
						DPadView.Direction.RIGHT_UP -> ControllerState.BUTTON_DPAD_RIGHT or ControllerState.BUTTON_DPAD_UP
						DPadView.Direction.RIGHT_DOWN -> ControllerState.BUTTON_DPAD_RIGHT or ControllerState.BUTTON_DPAD_DOWN
						null -> 0U
					})
		}
	}

	private fun buttonStateChanged(buttonMask: UInt) = { pressed: Boolean ->
		ownControllerState = ownControllerState.copy().apply {
			buttons =
				if(pressed)
					buttons or buttonMask
				else
					buttons and buttonMask.inv()

		}
	}

	// view id -> View, for every element that can be repositioned/hidden from
	// Ajustes > Diseño de controles (see ControlsLayoutStore.mappableElements).
	private fun elementViews(): Map<String, View> = mapOf(
		"dpadView" to binding.dpadView,
		"faceButtonsLayout" to binding.faceButtonsLayout,
		"leftAnalogStickView" to binding.leftAnalogStickView,
		"rightAnalogStickView" to binding.rightAnalogStickView,
		"touchpadView" to binding.touchpadView,
		"l1ButtonView" to binding.l1ButtonView,
		"l2ButtonView" to binding.l2ButtonView,
		"l3ButtonView" to binding.l3ButtonView,
		"r1ButtonView" to binding.r1ButtonView,
		"r2ButtonView" to binding.r2ButtonView,
		"r3ButtonView" to binding.r3ButtonView,
		"optionsButtonView" to binding.optionsButtonView,
		"shareButtonView" to binding.shareButtonView,
		"psButtonView" to binding.psButtonView
	)

	private fun comboButtonViews(): Map<String, ButtonView> = mapOf(
		"comboButtonView1" to binding.comboButtonView1,
		"comboButtonView2" to binding.comboButtonView2,
		"comboButtonView3" to binding.comboButtonView3,
		"comboButtonView4" to binding.comboButtonView4
	)

	// combo source id -> real ControllerState bit. L2/R2 excluded: they're analog
	// (0/255), handled separately below, not part of the `buttons` bitmask.
	private val comboMaskMap = mapOf(
		"crossButtonView" to ControllerState.BUTTON_CROSS,
		"moonButtonView" to ControllerState.BUTTON_MOON,
		"pyramidButtonView" to ControllerState.BUTTON_PYRAMID,
		"boxButtonView" to ControllerState.BUTTON_BOX,
		"l1ButtonView" to ControllerState.BUTTON_L1,
		"r1ButtonView" to ControllerState.BUTTON_R1,
		"l3ButtonView" to ControllerState.BUTTON_L3,
		"r3ButtonView" to ControllerState.BUTTON_R3,
		"optionsButtonView" to ControllerState.BUTTON_OPTIONS,
		"shareButtonView" to ControllerState.BUTTON_SHARE,
		"psButtonView" to ControllerState.BUTTON_PS
	)

	/** Applies saved offset/scale/visibility to every mappable element and makes it draggable. */
	private fun applyLayoutCustomization()
	{
		val store = ControlsLayoutStore(requireContext())
		elementViews().forEach { (id, view) ->
			val layout = store.getLayout(id)
			view.translationX = layout.dx
			view.translationY = layout.dy
			view.scaleX = layout.scale
			view.scaleY = layout.scale
			view.visibility = if(layout.visible) View.VISIBLE else View.GONE
			makeDraggable(view, id, store)
		}
	}

	/**
	 * Wires the (up to 4) user-defined combo button slots: applies their saved position,
	 * and maps a press to a simultaneous OR of every real button/trigger in the combo.
	 * Slots with no configured sourceIds stay hidden (default state from the XML).
	 */
	private fun setupComboSlots()
	{
		val store = ControlsLayoutStore(requireContext())
		comboButtonViews().forEach { (slotId, view) ->
			val combo = store.getCombo(slotId)
			if(combo.sourceIds.isEmpty())
			{
				view.visibility = View.GONE
				view.buttonPressedCallback = null
				return@forEach
			}

			val layout = store.getLayout(slotId)
			view.translationX = layout.dx
			view.translationY = layout.dy
			view.visibility = if(layout.visible) View.VISIBLE else View.GONE
			makeDraggable(view, slotId, store)

			val mask = combo.sourceIds.fold(0U) { acc, id -> acc or (comboMaskMap[id] ?: 0U) }
			val usesL2 = combo.sourceIds.contains("l2ButtonView")
			val usesR2 = combo.sourceIds.contains("r2ButtonView")
			view.buttonPressedCallback = { pressed ->
				ownControllerState = ownControllerState.copy().apply {
					buttons = if(pressed) buttons or mask else buttons and mask.inv()
					if(usesL2) l2State = if(pressed) 255U else 0U
					if(usesR2) r2State = if(pressed) 255U else 0U
				}
			}
		}
	}

	/**
	 * Drag-to-reposition, active only while ControlsLayoutStore.editModeEnabled is true.
	 * When edit mode is off, the listener returns false for every event so it falls through
	 * to the view's own onTouchEvent (normal gameplay input) untouched.
	 */
	private fun makeDraggable(view: View, viewId: String, store: ControlsLayoutStore)
	{
		var startRawX = 0f
		var startRawY = 0f
		var startDx = 0f
		var startDy = 0f
		view.setOnTouchListener { v, event ->
			if(!store.editModeEnabled)
				return@setOnTouchListener false
			when(event.actionMasked)
			{
				MotionEvent.ACTION_DOWN ->
				{
					startRawX = event.rawX
					startRawY = event.rawY
					startDx = v.translationX
					startDy = v.translationY
					true
				}
				MotionEvent.ACTION_MOVE ->
				{
					v.translationX = startDx + (event.rawX - startRawX)
					v.translationY = startDy + (event.rawY - startRawY)
					true
				}
				MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL ->
				{
					val current = store.getLayout(viewId)
					store.setLayout(viewId, current.copy(dx = v.translationX, dy = v.translationY))
					true
				}
				else -> false
			}
		}
	}
}