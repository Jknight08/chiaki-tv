// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.touchcontrols

import com.metallic.chiaki.R

/**
 * Catalog of icons and button shapes selectable for combo buttons.
 * Icons are deliberately NOT the face-button set (cross/triangle/circle/square)
 * so a combo button is instantly distinguishable from the stock buttons.
 */
object ComboButtonVisuals
{
	const val DEFAULT_ICON = "star"
	const val DEFAULT_SHAPE = "round"

	// key -> drawable resource
	val icons = linkedMapOf(
		"star" to R.drawable.combo_icon_star,
		"bolt" to R.drawable.combo_icon_bolt,
		"heart" to R.drawable.combo_icon_heart,
		"shield" to R.drawable.combo_icon_shield,
		"skull" to R.drawable.combo_icon_skull,
		"gear" to R.drawable.combo_icon_gear
	)

	// key -> drawable resource (button silhouette)
	val shapes = linkedMapOf(
		"round" to R.drawable.combo_shape_round,
		"square" to R.drawable.combo_shape_square,
		"ring" to R.drawable.combo_shape_ring,
		"star" to R.drawable.combo_shape_star,
		"pentagon" to R.drawable.combo_shape_pentagon,
		"hexagon" to R.drawable.combo_shape_hexagon
	)

	fun iconRes(key: String): Int = icons[key] ?: icons[DEFAULT_ICON]!!
	fun shapeRes(key: String): Int = shapes[key] ?: shapes[DEFAULT_SHAPE]!!
}