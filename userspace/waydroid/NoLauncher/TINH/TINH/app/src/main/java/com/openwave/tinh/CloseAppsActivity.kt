package com.openwave.tinh

import android.app.Activity
import android.app.ActivityManager
import android.os.Bundle
import android.util.Log

class CloseAppsActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        try {
            if (intent?.action == ACTION_CLOSE_APPS) closeRunningApps()
        } finally {
            finish()
        }
    }

    private fun closeRunningApps() {
        val manager = getSystemService(ActivityManager::class.java) ?: return
        val only = intent?.data?.takeIf { it.scheme == "package" }?.schemeSpecificPart
        val packages = if (only != null) listOf(only).filter { it != packageName }
            else RunningApps.packages(this)
        val forceStop = try {
            ActivityManager::class.java.getMethod("forceStopPackage", String::class.java)
        } catch (error: ReflectiveOperationException) {
            Log.w(TAG, "force-stop is unavailable", error)
            return
        }
        for (name in packages) {
            try {
                forceStop.invoke(manager, name)
                Log.i(TAG, "closed $name")
            } catch (error: ReflectiveOperationException) {
                Log.w(TAG, "could not close $name", error.cause ?: error)
            }
        }
        Log.i(TAG, "close request handled, ${packages.size} app(s)")
    }

    private companion object {
        const val TAG = "TINH"
        const val ACTION_CLOSE_APPS = "com.openwave.tinh.action.CLOSE_APPS"
    }
}
