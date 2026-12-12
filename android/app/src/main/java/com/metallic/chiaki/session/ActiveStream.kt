// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.session

/**
 * Sesión de streaming viva en el proceso.
 *
 * En TV la sesión se mantiene al pausar la actividad (ajustes rápidos del
 * televisor). Si el usuario sale con Home, el launcher hace *task reset* y crea
 * un MainActivity nuevo encima del StreamActivity, que sigue vivo con la sesión
 * conectada. Sin este registro, tocar la consola lanzaba una SEGUNDA sesión y la
 * consola respondía "Remote Play on Console is already in use".
 *
 * MainActivity consulta esto para volver al StreamActivity existente en vez de
 * abrir la lista.
 */
object ActiveStream
{
	@Volatile
	var session: StreamSession? = null

	val isAlive: Boolean get() = session?.isAlive == true

	fun register(s: StreamSession)
	{
		session = s
	}

	fun clear(s: StreamSession)
	{
		if(session === s)
			session = null
	}
}
