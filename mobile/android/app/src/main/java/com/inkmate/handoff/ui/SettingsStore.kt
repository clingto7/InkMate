package com.inkmate.handoff.ui

import android.content.SharedPreferences

/**
 * Minimal string/boolean key-value abstraction so app settings (backend URL,
 * trial-log opt-in) stay testable on the JVM without android.content.
 */
interface KeyValueStore {
    fun getString(key: String): String?
    fun putString(key: String, value: String)
    fun getBoolean(key: String, default: Boolean): Boolean
    fun putBoolean(key: String, value: Boolean)
}

/** [KeyValueStore] backed by [SharedPreferences] at runtime. */
class SharedPreferencesStore(private val prefs: SharedPreferences) : KeyValueStore {
    override fun getString(key: String): String? = prefs.getString(key, null)
    override fun putString(key: String, value: String) {
        prefs.edit().putString(key, value).apply()
    }

    override fun getBoolean(key: String, default: Boolean): Boolean =
        prefs.getBoolean(key, default)

    override fun putBoolean(key: String, value: Boolean) {
        prefs.edit().putBoolean(key, value).apply()
    }
}

/**
 * Persisted app settings, mirroring the desktop QSettings keys
 * (`tutor/backend`, trial-log opt-in) where the semantics carry over.
 */
class SettingsStore(private val store: KeyValueStore) {

    var backendUrl: String
        get() = store.getString(KEY_BACKEND)?.takeIf { it.isNotBlank() } ?: DEFAULT_BACKEND_URL
        set(value) = store.putString(KEY_BACKEND, value.trim().trimEnd('/'))

    /** False means the learner never opted into 试写记录. */
    var trialLogEnabled: Boolean
        get() = store.getBoolean(KEY_TRIAL_ENABLED, false)
        set(value) = store.putBoolean(KEY_TRIAL_ENABLED, value)

    companion object {
        private const val KEY_BACKEND = "tutor/backend"
        private const val KEY_TRIAL_ENABLED = "trial/enabled"

        /** Android emulator loopback to the host machine (desktop default is 127.0.0.1). */
        const val DEFAULT_BACKEND_URL = "http://10.0.2.2:8787"
    }
}
