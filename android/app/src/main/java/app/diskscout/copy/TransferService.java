package app.diskscout.copy;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;

import app.diskscout.MainActivity;

/**
 * Keeps transfers running while the app is in the background or the screen is off,
 * and shows their progress in a notification. Stops itself when the queue is idle.
 * Brought over from the retired FileCopier app (2026-12-06).
 */
public class TransferService extends Service {
    private static final String CHANNEL = "transfers";
    private static final int NOTIFICATION_ID = 1;
    private static final long WAKE_LOCK_TIMEOUT_MS = 6L * 60 * 60 * 1000;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private PowerManager.WakeLock wakeLock;
    private boolean started;

    public static void start(Context context) {
        try {
            context.startForegroundService(new Intent(context, TransferService.class));
        } catch (RuntimeException e) {
            // Not allowed from the background on newer Android; copies still run while the app is open.
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (!started) {
            started = true;
            NotificationManager nm = getSystemService(NotificationManager.class);
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Copies and moves", NotificationManager.IMPORTANCE_LOW));
            Notification n = build();
            if (Build.VERSION.SDK_INT >= 29) {
                startForeground(NOTIFICATION_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
            } else {
                startForeground(NOTIFICATION_ID, n);
            }
            PowerManager pm = getSystemService(PowerManager.class);
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "DiskScout:transfer");
            wakeLock.setReferenceCounted(false);
            // Released as soon as the queue is idle; the timeout is only a safety net.
            wakeLock.acquire(WAKE_LOCK_TIMEOUT_MS);
            handler.postDelayed(tick, 1000);
        }
        return START_NOT_STICKY;
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!Engine.shared.hasActiveWork()) {
                stopForeground(STOP_FOREGROUND_REMOVE);
                stopSelf();
                return;
            }
            getSystemService(NotificationManager.class).notify(NOTIFICATION_ID, build());
            handler.postDelayed(this, 1000);
        }
    };

    private Notification build() {
        Object[] s = Engine.shared.notificationSummary();
        int percent = (Integer) s[2];
        Intent open = new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        PendingIntent pi = PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle((String) s[0])
                .setContentText((String) s[1])
                .setProgress(100, Math.max(percent, 0), percent < 0)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setContentIntent(pi)
                .build();
    }

    @Override
    public void onDestroy() {
        handler.removeCallbacks(tick);
        if (wakeLock != null && wakeLock.isHeld()) wakeLock.release();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) { return null; }
}
