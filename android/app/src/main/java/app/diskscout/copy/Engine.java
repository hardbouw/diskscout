package app.diskscout.copy;

import android.content.Context;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.security.SecureRandom;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Comparator;
import java.util.Deque;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The copy engine: a queue of jobs run one at a time on a single worker thread.
 * Each job is scanned first (on a separate thread), then every file and folder in it
 * becomes a task with its own status. Same behaviour as the Mac app's engine.
 * Brought over from the retired FileCopier app (2026-12-06).
 */
public final class Engine {
    public static final Engine shared = new Engine();

    public static final int FILE = 0, DIR = 1, LINK = 2, WHOLE = 3;

    static final class Task {
        final String src, dst, display, scanError;
        final int kind;
        final long size, srcMtime;
        String state = "pending";
        String detail = "";
        volatile long copied;

        Task(String src, String dst, String display, int kind, long size, long srcMtime, String scanError) {
            this.src = src; this.dst = dst; this.display = display; this.kind = kind;
            this.size = size; this.srcMtime = srcMtime; this.scanError = scanError;
        }
    }

    static final class Job {
        final int id;
        final String op, policy, dest;
        final List<String> sources;
        String phase = "scanning";   // scanning, waiting, running, finished, cancelled, error
        String error = "";
        List<Task> tasks = new ArrayList<>();
        long totalBytes, processedBytes;
        int finished, done, skipped, failed, cancelled;
        int current = -1;
        volatile boolean cancel;
        double speed;
        long sampleAt, sampleBytes;

        Job(int id, String op, String policy, String dest, List<String> sources) {
            this.id = id; this.op = op; this.policy = policy; this.dest = dest; this.sources = sources;
        }

        boolean isActive() {
            return phase.equals("scanning") || phase.equals("waiting") || phase.equals("running");
        }

        boolean isMove() { return op.equals("move"); }

        long bytesNow() {
            long b = processedBytes;
            if (current >= 0 && current < tasks.size()) b += tasks.get(current).copied;
            return b;
        }
    }

    private static final class Cancelled extends Exception {}

    private static final class ScanError extends Exception {
        ScanError(String message) { super(message); }
    }

    private final Object lock = new Object();
    private final List<Job> jobs = new ArrayList<>();
    private final ExecutorService scanner = Executors.newSingleThreadExecutor();
    private final byte[] buffer = new byte[1 << 20];
    private final SecureRandom random = new SecureRandom();
    private boolean paused;
    private int nextId = 1;
    private Context appContext;

    private Engine() {
        Thread worker = new Thread(this::workerLoop, "DiskScout-copy");
        worker.setDaemon(true);
        worker.start();
    }

    public void init(Context context) {
        synchronized (lock) { appContext = context.getApplicationContext(); }
    }

    // ---------------------------------------------------------------- queue API

    public int enqueue(List<String> sources, String dest, String policy, String op) {
        Job job;
        synchronized (lock) {
            job = new Job(nextId++, op, policy, dest, sources);
            jobs.add(job);
        }
        startScan(job);
        return job.id;
    }

    private void startScan(final Job job) {
        Context ctx;
        synchronized (lock) { ctx = appContext; }
        if (ctx != null) TransferService.start(ctx);
        scanner.execute(() -> {
            List<Task> tasks = new ArrayList<>();
            long[] total = new long[1];
            String error = null;
            try {
                scan(job, tasks, total);
            } catch (ScanError e) {
                error = e.getMessage();
            } catch (Throwable e) {
                error = message(e);
            }
            synchronized (lock) {
                if (!job.phase.equals("scanning")) return;  // cancelled while scanning
                job.tasks = tasks;
                job.totalBytes = total[0];
                if (error != null) {
                    job.phase = "error";
                    job.error = error;
                } else {
                    job.phase = "waiting";
                }
                lock.notifyAll();
            }
        });
    }

    public void cancel(int id) {
        synchronized (lock) {
            Job job = find(id);
            if (job == null || !job.isActive()) return;
            job.cancel = true;
            if (!job.phase.equals("running")) {
                job.phase = "cancelled";
                for (Task t : job.tasks) {
                    if (t.state.equals("pending")) { t.state = "cancelled"; job.cancelled++; job.finished++; }
                }
            }
            lock.notifyAll();
        }
    }

    /** Runs a finished job again as a new job (already-copied files are skipped or replaced per its policy). Returns the new id, or -1. */
    public int retry(int id) {
        Job old;
        synchronized (lock) {
            old = find(id);
            if (old == null || old.isActive()) return -1;
            jobs.remove(old);
        }
        return enqueue(old.sources, old.dest, old.policy, old.op);
    }

    public void remove(int id) {
        synchronized (lock) {
            Job job = find(id);
            if (job == null) return;
            if (job.phase.equals("running")) return;
            if (job.isActive()) cancel(id);
            jobs.remove(job);
        }
    }

    public void clearFinished() {
        synchronized (lock) {
            Iterator<Job> it = jobs.iterator();
            while (it.hasNext()) if (!it.next().isActive()) it.remove();
        }
    }

    public void setPaused(boolean value) {
        synchronized (lock) { paused = value; lock.notifyAll(); }
    }

    public boolean hasActiveWork() {
        synchronized (lock) {
            for (Job j : jobs) if (j.isActive()) return true;
            return false;
        }
    }

    private Job find(int id) {
        for (Job j : jobs) if (j.id == id) return j;
        return null;
    }

    // ---------------------------------------------------------------- snapshots for the UI

    /** A copy of one job's state, safe to read on the main thread. */
    public static final class JobInfo {
        public final int id;
        public final boolean move;
        public final String policy, dest, phase, error, currentName;
        public final List<String> sources;
        public final int count, finished, done, skipped, failed, cancelled;
        public final long totalBytes, bytes;
        public final double speed;

        JobInfo(Job j, long bytes) {
            id = j.id; move = j.isMove(); policy = j.policy; dest = j.dest; phase = j.phase; error = j.error;
            currentName = j.current >= 0 && j.current < j.tasks.size() ? j.tasks.get(j.current).display : "";
            sources = Collections.unmodifiableList(new ArrayList<>(j.sources));
            count = j.tasks.size(); finished = j.finished; done = j.done; skipped = j.skipped;
            failed = j.failed; cancelled = j.cancelled; totalBytes = j.totalBytes; this.bytes = bytes; speed = j.speed;
        }

        public boolean isActive() {
            return phase.equals("scanning") || phase.equals("waiting") || phase.equals("running");
        }
    }

    /** One file or folder of a job. kind: FILE, DIR, LINK or WHOLE. */
    public static final class TaskInfo {
        public final int index, kind;
        public final String src, display, state, detail;
        public final long size, copied;

        TaskInfo(int index, Task t) {
            this.index = index; kind = t.kind; src = t.src; display = t.display; state = t.state;
            detail = t.detail; size = t.size; copied = t.state.equals("copying") ? t.copied : 0;
        }
    }

    public boolean isPaused() {
        synchronized (lock) { return paused; }
    }

    public List<JobInfo> jobs() {
        synchronized (lock) {
            long now = System.nanoTime();
            List<JobInfo> out = new ArrayList<>();
            for (Job j : jobs) {
                long bytes = j.bytesNow();
                if (j.phase.equals("running")) {
                    if (j.sampleAt == 0) { j.sampleAt = now; j.sampleBytes = bytes; }
                    double dt = (now - j.sampleAt) / 1e9;
                    if (dt >= 0.4) {
                        double inst = (bytes - j.sampleBytes) / dt;
                        j.speed = j.speed == 0 ? inst : j.speed * 0.75 + inst * 0.25;
                        j.sampleAt = now; j.sampleBytes = bytes;
                    }
                    if (paused) j.speed = 0;
                }
                out.add(new JobInfo(j, bytes));
            }
            return out;
        }
    }

    /** filter: all, remaining, done, issues. At most `limit` tasks are returned. */
    public List<TaskInfo> tasks(int id, String filter, int limit) {
        synchronized (lock) {
            List<TaskInfo> out = new ArrayList<>();
            Job j = find(id);
            if (j == null) return out;
            for (int i = 0; i < j.tasks.size() && out.size() < limit; i++) {
                Task t = j.tasks.get(i);
                boolean match;
                switch (filter) {
                    case "remaining": match = t.state.equals("pending") || t.state.equals("copying"); break;
                    case "done": match = t.state.equals("done"); break;
                    case "issues": match = t.state.equals("failed") || t.state.equals("skipped") || t.state.equals("cancelled"); break;
                    default: match = true;
                }
                if (match) out.add(new TaskInfo(i, t));
            }
            return out;
        }
    }

    /** Every task of a job (for keeping remembered folder sizes right once it ends). */
    public List<TaskInfo> allTasks(int id) {
        return tasks(id, "all", Integer.MAX_VALUE);
    }

    /** For the foreground notification: {title, text, percent (-1 = indeterminate)}. */
    public Object[] notificationSummary() {
        synchronized (lock) {
            int active = 0;
            Job running = null;
            for (Job j : jobs) {
                if (!j.isActive()) continue;
                active++;
                if (running == null && j.phase.equals("running")) running = j;
            }
            if (running == null) {
                return new Object[]{"Disk Scout", active > 0 ? "Preparing…" : "Done", -1};
            }
            String verb = running.isMove() ? "Moving" : "Copying";
            String title = (paused ? "Paused — " : "") + verb + " to " + new File(running.dest).getName();
            String text = (running.finished + 1 > running.tasks.size() ? running.tasks.size() : running.finished + 1)
                    + " of " + running.tasks.size() + " items";
            if (active > 1) text += " · " + (active - 1) + " more queued";
            int percent = running.totalBytes > 0 ? (int) (running.bytesNow() * 100 / running.totalBytes)
                    : running.tasks.isEmpty() ? 0 : running.finished * 100 / running.tasks.size();
            return new Object[]{title, text, Math.min(100, Math.max(0, percent))};
        }
    }

    // ---------------------------------------------------------------- scanning

    private void scan(Job job, List<Task> out, long[] total) throws ScanError, IOException {
        File dest = new File(job.dest);
        if (!dest.isDirectory()) throw new ScanError("The destination folder no longer exists.");
        String destCanon = dest.getCanonicalPath();
        long destDev = device(dest.getPath(), false);
        boolean move = job.isMove();
        boolean keepBoth = job.policy.equals("keepBoth");
        boolean skip = job.policy.equals("skip");
        String verb = move ? "move" : "copy";
        long needed = 0;

        for (String sp : job.sources) {
            if (job.cancel) return;
            File s = new File(sp);
            String name = s.getName();
            boolean isLink = Files.isSymbolicLink(s.toPath());
            if (!isLink && !s.exists()) {
                out.add(new Task(sp, new File(dest, name).getPath(), name, FILE, 0, 0, "No longer exists"));
                continue;
            }
            boolean isDir = !isLink && s.isDirectory();
            File parent = s.getAbsoluteFile().getParentFile();
            String parentCanon = parent == null ? "" : parent.getCanonicalPath();
            if (parentCanon.equals(destCanon) && (move || !keepBoth)) {
                throw new ScanError("“" + name + "” is already in that folder. Pick a different destination"
                        + (move ? "." : ", or use Keep Both to duplicate it."));
            }
            if (isDir) {
                String sc = s.getCanonicalPath();
                if (destCanon.equals(sc) || destCanon.startsWith(sc + "/")) {
                    throw new ScanError("Can't " + verb + " “" + name + "” into itself.");
                }
            }
            File target = new File(dest, name);
            if (isDir && keepBoth && exists(target)) target = uniquePath(target);
            boolean sameDev = device(sp, true) == destDev && destDev != -1;

            // A move within one storage volume of a folder whose name is free is a single rename.
            if (move && sameDev && isDir && !exists(target)) {
                out.add(new Task(sp, target.getPath(), name, WHOLE, 0, s.lastModified(), null));
                continue;
            }

            Deque<Object[]> stack = new ArrayDeque<>();
            stack.push(new Object[]{s, target, name});
            while (!stack.isEmpty()) {
                if (job.cancel) return;
                Object[] e = stack.pop();
                File f = (File) e[0];
                File t = (File) e[1];
                String disp = (String) e[2];
                if (Files.isSymbolicLink(f.toPath())) {
                    out.add(new Task(f.getPath(), t.getPath(), disp, LINK, 0, 0, null));
                } else if (f.isDirectory()) {
                    File[] kids = f.listFiles();
                    out.add(new Task(f.getPath(), t.getPath(), disp, DIR, 0, f.lastModified(),
                            kids == null ? "Couldn't read this folder" : null));
                    if (kids == null) continue;
                    Arrays.sort(kids, new Comparator<File>() {
                        @Override public int compare(File a, File b) {
                            return a.getName().compareToIgnoreCase(b.getName());
                        }
                    });
                    for (int i = kids.length - 1; i >= 0; i--) {
                        File k = kids[i];
                        stack.push(new Object[]{k, new File(t, k.getName()), disp + "/" + k.getName()});
                    }
                } else {
                    long size = f.length();
                    out.add(new Task(f.getPath(), t.getPath(), disp, FILE, size, f.lastModified(), null));
                    total[0] += size;
                    if (!(move && sameDev) && !(skip && exists(t))) needed += size;
                }
            }
        }

        if (needed > 0) {
            long free = dest.getUsableSpace();
            if (needed > free) {
                throw new ScanError("Not enough space: this needs " + formatBytes(needed)
                        + " but only " + formatBytes(free) + " is free.");
            }
        }
    }

    // ---------------------------------------------------------------- running

    private void workerLoop() {
        while (true) {
            Job job = null;
            synchronized (lock) {
                while (job == null) {
                    for (Job j : jobs) if (j.phase.equals("waiting")) { job = j; break; }
                    if (job == null) {
                        try { lock.wait(); } catch (InterruptedException e) { return; }
                    }
                }
                job.phase = "running";
            }
            try {
                run(job);
            } catch (Throwable t) {
                synchronized (lock) {
                    job.phase = "error";
                    job.error = message(t);
                    job.current = -1;
                }
            }
        }
    }

    private void run(Job job) {
        List<Task> tasks = job.tasks;
        List<Task> createdDirs = new ArrayList<>();
        for (int i = 0; i < tasks.size(); i++) {
            Task t = tasks.get(i);
            if (!waitWhilePaused(job)) { cancelRest(job, i); break; }
            synchronized (lock) { t.state = "copying"; job.current = i; }
            String[] result;
            try {
                result = perform(job, t, createdDirs);
            } catch (Cancelled c) {
                finishTask(job, t, "cancelled", "Cancelled — original left in place");
                cancelRest(job, i + 1);
                break;
            } catch (Throwable e) {
                result = new String[]{"failed", message(e)};
            }
            finishTask(job, t, result[0], result[1]);
        }

        // Folder dates: set after their contents are written, deepest first.
        Collections.sort(createdDirs, new Comparator<Task>() {
            @Override public int compare(Task a, Task b) { return depth(b.dst) - depth(a.dst); }
        });
        for (Task t : createdDirs) {
            if (t.srcMtime > 0) new File(t.dst).setLastModified(t.srcMtime);
        }

        // Moves: remove the source folders that are now empty, deepest first.
        if (job.isMove()) {
            List<Task> dirs = new ArrayList<>();
            for (Task t : tasks) if (t.kind == DIR) dirs.add(t);
            Collections.sort(dirs, new Comparator<Task>() {
                @Override public int compare(Task a, Task b) { return depth(b.src) - depth(a.src); }
            });
            for (Task t : dirs) {
                File d = new File(t.src);
                String[] left = d.list();
                if (left != null && left.length == 0) d.delete();
            }
        }

        synchronized (lock) {
            job.phase = job.cancel ? "cancelled" : "finished";
            job.current = -1;
            job.speed = 0;
        }
    }

    private String[] perform(Job job, Task t, List<Task> createdDirs) throws Exception {
        boolean move = job.isMove();
        switch (t.kind) {
            case DIR: {
                if (t.scanError != null) return new String[]{"failed", t.scanError};
                File d = new File(t.dst);
                // Never merge through a link: the files would land wherever it points.
                if (Files.isSymbolicLink(d.toPath())) return new String[]{"failed", "A link with this name already exists"};
                if (d.isDirectory()) return new String[]{"done", "Merged into existing folder"};
                if (exists(d)) return new String[]{"failed", "A file with this name already exists"};
                Os.mkdir(t.dst, 0775);
                createdDirs.add(t);
                return new String[]{"done", "Created"};
            }
            case WHOLE: {
                if (exists(new File(t.dst))) return new String[]{"failed", "Something with this name appeared in the destination — try again"};
                if (!exists(new File(t.src))) return new String[]{"failed", "No longer exists"};
                Os.rename(t.src, t.dst);
                return new String[]{"done", "Moved"};
            }
            default: {
                if (t.scanError != null) return new String[]{"failed", t.scanError};
                File src = new File(t.src);
                if (!exists(src)) return new String[]{"failed", "No longer exists"};
                File target = new File(t.dst);
                String note = move ? "Moved" : "Copied";
                if (exists(target)) {
                    switch (job.policy) {
                        case "skip":
                            return new String[]{"skipped", "Already exists"};
                        case "keepBoth":
                            target = uniquePath(target);
                            note = "Saved as “" + target.getName() + "”";
                            break;
                        default:
                            if (target.isDirectory() && !Files.isSymbolicLink(target.toPath())) {
                                return new String[]{"failed", "A folder with this name already exists"};
                            }
                            note = "Replaced";
                    }
                }
                if (move) {
                    try {
                        Os.rename(t.src, target.getPath());
                        return new String[]{"done", note};
                    } catch (ErrnoException e) {
                        if (e.errno != OsConstants.EXDEV) throw e;
                    }
                    copyItem(job, t, src, target);
                    if (!src.delete()) return new String[]{"done", "Copied, but couldn't remove the original"};
                    return new String[]{"done", note};
                }
                copyItem(job, t, src, target);
                return new String[]{"done", note};
            }
        }
    }

    private void copyItem(Job job, Task t, File src, File target) throws Exception {
        if (t.kind == LINK) {
            java.nio.file.Path link = Files.readSymbolicLink(src.toPath());
            Files.deleteIfExists(target.toPath());
            Files.createSymbolicLink(target.toPath(), link);
            return;
        }
        copyData(job, t, src, target);
    }

    /** Copies to a hidden temp file next to the target, then renames it into place. */
    private void copyData(Job job, Task t, File src, File target) throws Exception {
        String base = target.getName();
        if (base.length() > 120) base = base.substring(0, 120);
        File tmp = new File(target.getParentFile(), "." + base + ".fccopy-" + randomHex());
        boolean ok = false;
        try {
            try (FileInputStream in = new FileInputStream(src);
                 FileOutputStream out = new FileOutputStream(tmp)) {
                int n;
                long copied = 0;
                while ((n = in.read(buffer)) > 0) {
                    out.write(buffer, 0, n);
                    copied += n;
                    t.copied = copied;
                    if (!waitWhilePaused(job)) throw new Cancelled();
                }
                out.getFD().sync();
            }
            if (t.srcMtime > 0) tmp.setLastModified(t.srcMtime);
            Os.rename(tmp.getPath(), target.getPath());
            ok = true;
        } finally {
            if (!ok) tmp.delete();
        }
    }

    /** Blocks while the queue is paused. Returns false if the job was cancelled. */
    private boolean waitWhilePaused(Job job) {
        synchronized (lock) {
            while (paused && !job.cancel) {
                try { lock.wait(); } catch (InterruptedException e) { return false; }
            }
            return !job.cancel;
        }
    }

    private void finishTask(Job job, Task t, String state, String detail) {
        synchronized (lock) {
            t.state = state;
            t.detail = detail == null ? "" : detail;
            t.copied = 0;
            job.finished++;
            if (t.kind == FILE) job.processedBytes += t.size;
            switch (state) {
                case "done": job.done++; break;
                case "skipped": job.skipped++; break;
                case "failed": job.failed++; break;
                default: job.cancelled++;
            }
        }
    }

    private void cancelRest(Job job, int from) {
        synchronized (lock) {
            for (int i = from; i < job.tasks.size(); i++) {
                Task t = job.tasks.get(i);
                if (!t.state.equals("pending")) continue;
                t.state = "cancelled";
                job.cancelled++;
                job.finished++;
                if (t.kind == FILE) job.processedBytes += t.size;
            }
        }
    }

    // ---------------------------------------------------------------- helpers

    private String randomHex() {
        return String.format(Locale.ROOT, "%08x", random.nextInt());
    }

    static boolean exists(File f) {
        return Files.exists(f.toPath(), LinkOption.NOFOLLOW_LINKS);
    }

    static long device(String path, boolean noFollow) {
        try {
            return noFollow ? Os.lstat(path).st_dev : Os.stat(path).st_dev;
        } catch (ErrnoException e) {
            return -1;
        }
    }

    private static int depth(String path) {
        int n = 0;
        for (int i = 0; i < path.length(); i++) if (path.charAt(i) == '/') n++;
        return n;
    }

    /** "name.ext" → "name 2.ext", "name 3.ext"… (folders: "Name 2"). */
    static File uniquePath(File f) {
        String name = f.getName();
        String stem = name, ext = "";
        int dot = name.lastIndexOf('.');
        if (dot > 0 && !f.isDirectory()) { stem = name.substring(0, dot); ext = name.substring(dot); }
        for (int i = 2; ; i++) {
            File c = new File(f.getParentFile(), stem + " " + i + ext);
            if (!exists(c)) return c;
        }
    }

    static String message(Throwable e) {
        if (e instanceof ErrnoException) return Os.strerror(((ErrnoException) e).errno);
        String m = e.getMessage();
        if (m == null) return e.getClass().getSimpleName();
        int open = m.lastIndexOf('('), close = m.lastIndexOf(')');
        if (open >= 0 && close > open && close == m.length() - 1) return m.substring(open + 1, close);
        return m;
    }

    static String formatBytes(long b) {
        if (b < 1000) return b + " bytes";
        String[] units = {"KB", "MB", "GB", "TB"};
        double v = b;
        int u = -1;
        while (v >= 1000 && u < units.length - 1) { v /= 1000; u++; }
        return String.format(Locale.getDefault(), v < 10 ? "%.1f %s" : "%.0f %s", v, units[u]);
    }
}
