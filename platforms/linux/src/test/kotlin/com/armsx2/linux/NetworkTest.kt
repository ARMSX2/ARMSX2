// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import java.net.HttpURLConnection
import java.net.URI
import javax.net.ssl.HttpsURLConnection
import kotlin.test.Test
import kotlin.test.assertIs

class NetworkTest {
    @Test
    fun downloadProtocolsAvailable() {
        // Creating the connection exercises the protocol lookup without sending a request.
        for (protocol in listOf("http", "https")) {
            val connection = URI("$protocol://example.invalid/").toURL().openConnection()
            assertIs<HttpURLConnection>(connection)
            if (protocol == "https") assertIs<HttpsURLConnection>(connection)
        }
    }
}
