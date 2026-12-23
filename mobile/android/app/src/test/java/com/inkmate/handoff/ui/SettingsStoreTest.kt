package com.inkmate.handoff.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Settings persistence behavior over an in-memory key-value store. */
class SettingsStoreTest {

    private class FakeStore : KeyValueStore {
        val strings = HashMap<String, String>()
        val booleans = HashMap<String, Boolean>()

        override fun getString(key: String): String? = strings[key]
        override fun putString(key: String, value: String) {
            strings[key] = value
        }

        override fun getBoolean(key: String, default: Boolean): Boolean = booleans[key] ?: default
        override fun putBoolean(key: String, value: Boolean) {
            booleans[key] = value
        }
    }

    @Test
    fun `backend url defaults to the emulator loopback`() {
        val settings = SettingsStore(FakeStore())
        assertEquals("http://10.0.2.2:8787", settings.backendUrl)
    }

    @Test
    fun `backend url persists trimmed values`() {
        val store = FakeStore()
        val settings = SettingsStore(store)
        settings.backendUrl = "  https://tutor.example.com/  "
        assertEquals("https://tutor.example.com", settings.backendUrl)
        assertEquals("https://tutor.example.com", SettingsStore(store).backendUrl)
    }

    @Test
    fun `blank backend url falls back to the default`() {
        val store = FakeStore()
        val settings = SettingsStore(store)
        settings.backendUrl = "   "
        assertEquals("http://10.0.2.2:8787", settings.backendUrl)
    }

    @Test
    fun `trial opt-in persists across store reopens`() {
        val store = FakeStore()
        val settings = SettingsStore(store)
        assertFalse(settings.trialLogEnabled)
        settings.trialLogEnabled = true
        assertTrue(SettingsStore(store).trialLogEnabled)
    }
}
