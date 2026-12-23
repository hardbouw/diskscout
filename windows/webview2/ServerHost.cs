using System.ComponentModel;
using System.Diagnostics;
using System.Net;
using System.Net.Http.Json;
using System.Net.Sockets;
using System.Text;

namespace DiskScout;

/// <summary>Problems the window explains to the user instead of showing a crash.</summary>
sealed class StartupException(string title, string message) : Exception(message)
{
    public string Title { get; } = title;
}

/// <summary>
/// Starts the web version's local server (app.py) with Python, or attaches to one that is
/// already running. The server is told to stop when this process exits (--exit-with).
/// </summary>
sealed class ServerHost
{
    const int FirstPort = 8765;  // the web version's default, so settings saved by the page carry over
    const int PortsToTry = 10;
    static readonly TimeSpan StartTimeout = TimeSpan.FromSeconds(20);
    static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(2) };

    public Uri Address { get; }

    ServerHost(Uri address) => Address = address;

    public static string DataFolder { get; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "DiskScout");

    public static string LogFile { get; } = Path.Combine(DataFolder, "server.log");

    public static async Task<ServerHost> StartAsync(CancellationToken cancel)
    {
        string serverFolder = FindServerFolder();
        string python = await FindPythonAsync(cancel);

        for (int port = FirstPort; port < FirstPort + PortsToTry; port++)
        {
            var address = new Uri($"http://127.0.0.1:{port}/");
            if (await IsDiskScoutAsync(address, cancel))
            {
                return new ServerHost(address);  // already running (another copy, or app.py by hand)
            }
            if (!IsPortFree(port))
            {
                continue;  // something else uses this port
            }
            Launch(python, serverFolder, port);
            await WaitUntilReadyAsync(address, cancel);
            return new ServerHost(address);
        }
        throw new StartupException(
            "No free port",
            $"Ports {FirstPort} to {FirstPort + PortsToTry - 1} are all in use by other programs.");
    }

    /// <summary>
    /// The folder holding app.py and web\: "server" next to the installed app, or the
    /// repository root when running from a build folder inside windows\.
    /// </summary>
    static string FindServerFolder()
    {
        var candidates = new List<string>();
        string? custom = Environment.GetEnvironmentVariable("DISKSCOUT_SERVER_DIR");
        if (!string.IsNullOrEmpty(custom))
        {
            candidates.Add(custom);
        }
        candidates.Add(Path.Combine(AppContext.BaseDirectory, "server"));
        for (var folder = new DirectoryInfo(AppContext.BaseDirectory); folder != null; folder = folder.Parent)
        {
            candidates.Add(folder.FullName);
        }
        foreach (string folder in candidates)
        {
            if (File.Exists(Path.Combine(folder, "app.py")) && File.Exists(Path.Combine(folder, "web", "index.html")))
            {
                return folder;
            }
        }
        throw new StartupException(
            "Disk Scout's files are missing",
            $"app.py and the web folder weren't found in {Path.Combine(AppContext.BaseDirectory, "server")}. " +
            "Run windows\\build.ps1 again to reinstall.");
    }

    /// <summary>Finds Python 3.9 or newer: DISKSCOUT_PYTHON, the py launcher, then python on PATH.</summary>
    static async Task<string> FindPythonAsync(CancellationToken cancel)
    {
        var candidates = new List<(string File, string[] Arguments)>();
        string? custom = Environment.GetEnvironmentVariable("DISKSCOUT_PYTHON");
        if (!string.IsNullOrEmpty(custom))
        {
            candidates.Add((custom, []));
        }
        candidates.Add(("py", ["-3"]));
        candidates.Add(("python", []));

        const string probe = "import sys; print(sys.executable); print(int(sys.version_info >= (3, 9)))";
        foreach (var (file, arguments) in candidates)
        {
            var start = new ProcessStartInfo(file)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            };
            foreach (string argument in arguments)
            {
                start.ArgumentList.Add(argument);
            }
            start.ArgumentList.Add("-c");
            start.ArgumentList.Add(probe);
            Process? process = null;
            try
            {
                process = Process.Start(start);
                if (process == null)
                {
                    continue;
                }
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancel);
                timeout.CancelAfter(TimeSpan.FromSeconds(15));
                _ = process.StandardError.ReadToEndAsync(timeout.Token);  // drained, not used
                string output = await process.StandardOutput.ReadToEndAsync(timeout.Token);
                await process.WaitForExitAsync(timeout.Token);
                string[] lines = output.Split('\n', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
                if (process.ExitCode == 0 && lines.Length >= 2 && lines[1] == "1" && File.Exists(lines[0]))
                {
                    return lines[0];
                }
            }
            catch (Win32Exception)
            {
                // Not installed under this name; try the next one.
            }
            catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
            {
                // This one hung; try the next one.
                try { process?.Kill(); } catch (InvalidOperationException) { }
            }
            finally
            {
                process?.Dispose();
            }
        }
        throw new StartupException(
            "Python is needed",
            "Disk Scout for Windows runs the web version's server, which needs Python 3.9 or newer. " +
            "Install Python from python.org (or run \"winget install Python.Python.3.13\"), then open Disk Scout again. " +
            "To use a particular Python, set DISKSCOUT_PYTHON to its python.exe.");
    }

    static void Launch(string python, string serverFolder, int port)
    {
        Directory.CreateDirectory(DataFolder);
        var log = new StreamWriter(LogFile, append: false, Encoding.UTF8) { AutoFlush = true };
        log.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} Starting {python} in {serverFolder} on port {port}");

        var start = new ProcessStartInfo(python)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            WorkingDirectory = serverFolder,
        };
        foreach (string argument in new[]
        {
            "-u", Path.Combine(serverFolder, "app.py"),
            "--port", port.ToString(),
            "--no-browser",
            "--background",
            "--exit-with", Environment.ProcessId.ToString(),
        })
        {
            start.ArgumentList.Add(argument);
        }
        start.Environment["PYTHONUTF8"] = "1";
        start.Environment["PYTHONDONTWRITEBYTECODE"] = "1";

        var process = new Process { StartInfo = start, EnableRaisingEvents = true };
        DataReceivedEventHandler write = (_, line) =>
        {
            if (line.Data != null)
            {
                lock (log)
                {
                    log.WriteLine(line.Data);
                }
            }
        };
        process.OutputDataReceived += write;
        process.ErrorDataReceived += write;
        process.Exited += (_, _) =>
        {
            lock (log)
            {
                log.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} Server exited with code {process.ExitCode}");
            }
        };
        process.Start();
        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        Server = process;
    }

    /// <summary>The server this window started, if it started one.</summary>
    static Process? Server { get; set; }

    static async Task WaitUntilReadyAsync(Uri address, CancellationToken cancel)
    {
        var stopwatch = Stopwatch.StartNew();
        while (stopwatch.Elapsed < StartTimeout)
        {
            if (await IsDiskScoutAsync(address, cancel))
            {
                return;
            }
            if (Server is { HasExited: true })
            {
                await Task.Delay(200, cancel);  // let the last lines reach the log
                throw new StartupException("Disk Scout's server stopped", "The server stopped while starting.\n\n" + LogTail());
            }
            await Task.Delay(150, cancel);
        }
        throw new StartupException("Disk Scout's server didn't start", "The server didn't answer in time.\n\n" + LogTail());
    }

    static async Task<bool> IsDiskScoutAsync(Uri address, CancellationToken cancel)
    {
        try
        {
            var reply = await Http.GetFromJsonAsync<Ping>(new Uri(address, "api/ping"), cancel);
            return reply?.app == "diskscout";
        }
        catch (Exception error) when (!cancel.IsCancellationRequested && IsNoAnswer(error))
        {
            return false;
        }
    }

    // Nothing listening, a timeout, or something that isn't Disk Scout on that port.
    static bool IsNoAnswer(Exception error)
    {
        return error is HttpRequestException or TaskCanceledException or System.Text.Json.JsonException or NotSupportedException;
    }

    sealed record Ping(string? app);

    static bool IsPortFree(int port)
    {
        try
        {
            var listener = new TcpListener(IPAddress.Loopback, port);
            listener.Start();
            listener.Stop();
            return true;
        }
        catch (SocketException)
        {
            return false;
        }
    }

    public static string LogTail(int lines = 20)
    {
        try
        {
            using var stream = new FileStream(LogFile, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            using var reader = new StreamReader(stream);
            var all = reader.ReadToEnd().Split('\n');
            return string.Join("\n", all.TakeLast(lines)).Trim();
        }
        catch (IOException)
        {
            return $"(No log at {LogFile}.)";
        }
    }
}
