package io.github.nimiz.clipitto

import android.app.AlarmManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.os.SystemClock

/** Takes a copied password off the clipboard after a minute, also when Android has stopped the app by then. */
class ClearClipboard : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        // Much too late, there is probably something else on the clipboard. (Android does not let an app in the background look.)
        if (SystemClock.elapsedRealtime() - intent.getLongExtra(DUE, 0) < LATEST_MS) {
            context.getSystemService(ClipboardManager::class.java).clearPrimaryClip()
        }
    }

    companion object {
        private const val DUE = "due"
        private const val AFTER_MS = 60_000L
        private const val LATEST_MS = 120_000L

        fun schedule(context: Context) {
            val due = SystemClock.elapsedRealtime() + AFTER_MS
            context.getSystemService(AlarmManager::class.java)
                .setAndAllowWhileIdle(AlarmManager.ELAPSED_REALTIME_WAKEUP, due, pending(context, due))
        }

        fun cancel(context: Context) = context.getSystemService(AlarmManager::class.java).cancel(pending(context, 0))

        private fun pending(context: Context, due: Long): PendingIntent = PendingIntent.getBroadcast(
            context, 0, Intent(context, ClearClipboard::class.java).putExtra(DUE, due),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
    }
}
