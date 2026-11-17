using System.Diagnostics;
using System.Net;
using System.Text.Json;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace DiskScout;

/// <summary>The app window: a WebView2 showing the web version served by app.py.</summary>
sealed class MainForm : Form
{
    static readonly Color PageBackground = Color.FromArgb(0x10, 0x13, 0x11);  // web/style.css body
    static readonly string WindowFile = Path.Combine(ServerHost.DataFolder, "window.json");

    readonly WebView2 webView = new() { Dock = DockStyle.Fill, DefaultBackgroundColor = PageBackground };
    // Shown over the page while the server starts. (A "starting" web page would end up in
    // the back history, so Alt+← could return to it.)
    readonly Label startingLabel = new()
    {
        Dock = DockStyle.Fill,
        Text = "Starting Disk Scout…",
        TextAlign = ContentAlignment.MiddleCenter,
        ForeColor = Color.FromArgb(0x8d, 0x95, 0x8d),
        BackColor = PageBackground,
        Font = new Font("Segoe UI", 11f),
    };
    readonly CancellationTokenSource closing = new();
    Uri? address;

    public MainForm()
    {
        Text = "Disk Scout";
        BackColor = PageBackground;
        MinimumSize = new Size(560, 420);
        StartPosition = FormStartPosition.Manual;
        Icon = Icon.ExtractAssociatedIcon(Environment.ProcessPath!);
        Controls.Add(webView);
        Controls.Add(startingLabel);
        startingLabel.BringToFront();
        RestorePlacement();
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        NativeMethods.UseDarkTitleBar(Handle);
    }

    protected override async void OnShown(EventArgs e)
    {
        base.OnShown(e);
        try
        {
            await StartAsync();
        }
        catch (OperationCanceledException) when (closing.IsCancellationRequested)
        {
            // The window closed while starting.
        }
        catch (Exception error)
        {
            MessageBox.Show(this, error.Message, "Disk Scout couldn't start", MessageBoxButtons.OK, MessageBoxIcon.Error);
            Close();
        }
    }

    async Task StartAsync()
    {
        try
        {
            var environment = await CoreWebView2Environment.CreateAsync(
                userDataFolder: Path.Combine(ServerHost.DataFolder, "WebView2"));
            await webView.EnsureCoreWebView2Async(environment);
        }
        catch (WebView2RuntimeNotFoundException)
        {
            var answer = MessageBox.Show(this,
                "Disk Scout needs the Microsoft Edge WebView2 Runtime, which comes with Windows 11. " +
                "Open the download page now?",
                "WebView2 is needed", MessageBoxButtons.YesNo, MessageBoxIcon.Information);
            if (answer == DialogResult.Yes)
            {
                OpenInBrowser(new Uri("https://developer.microsoft.com/microsoft-edge/webview2/"));
            }
            Close();
            return;
        }

        var core = webView.CoreWebView2;
        core.Settings.AreDevToolsEnabled = Debugger.IsAttached || Environment.GetEnvironmentVariable("DISKSCOUT_DEVTOOLS") == "1";
        core.Settings.IsStatusBarEnabled = false;
        core.Settings.IsGeneralAutofillEnabled = false;
        core.Settings.IsPasswordAutosaveEnabled = false;
        core.Settings.AreHostObjectsAllowed = false;
        core.Settings.IsWebMessageEnabled = false;
        core.NavigationStarting += OnNavigationStarting;
        core.NewWindowRequested += OnNewWindowRequested;
        core.DocumentTitleChanged += (_, _) => Text = string.IsNullOrWhiteSpace(core.DocumentTitle) ? "Disk Scout" : core.DocumentTitle;
        core.ProcessFailed += OnProcessFailed;
        core.NavigationCompleted += (_, _) => startingLabel.Visible = false;

        try
        {
            var server = await ServerHost.StartAsync(closing.Token);
            address = server.Address;
            core.Navigate(address.AbsoluteUri);
        }
        catch (StartupException error)
        {
            core.NavigateToString(StatusPage(error.Title, error.Message));
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            core.NavigateToString(StatusPage("Disk Scout couldn't start", error.ToString()));
        }
    }

    bool IsAppPage(Uri uri) => address != null && uri.Scheme == address.Scheme && uri.Authority == address.Authority;

    void OnNavigationStarting(object? sender, CoreWebView2NavigationStartingEventArgs e)
    {
        // The status pages from NavigateToString arrive as data: URLs; they stay in the window.
        if (e.Uri.StartsWith("data:", StringComparison.Ordinal) || e.Uri.StartsWith("about:", StringComparison.Ordinal))
        {
            return;
        }
        if (Uri.TryCreate(e.Uri, UriKind.Absolute, out var uri) && IsAppPage(uri))
        {
            return;
        }
        // Anything else (there are no outside links today) opens in the default browser.
        e.Cancel = true;
        if (uri != null)
        {
            OpenInBrowser(uri);
        }
    }

    void OnNewWindowRequested(object? sender, CoreWebView2NewWindowRequestedEventArgs e)
    {
        e.Handled = true;
        if (!Uri.TryCreate(e.Uri, UriKind.Absolute, out var uri))
        {
            return;
        }
        if (IsAppPage(uri))
        {
            webView.CoreWebView2.Navigate(uri.AbsoluteUri);
        }
        else
        {
            OpenInBrowser(uri);
        }
    }

    void OnProcessFailed(object? sender, CoreWebView2ProcessFailedEventArgs e)
    {
        if (e.ProcessFailedKind == CoreWebView2ProcessFailedKind.RenderProcessExited ||
            e.ProcessFailedKind == CoreWebView2ProcessFailedKind.RenderProcessUnresponsive)
        {
            webView.CoreWebView2?.Reload();
        }
    }

    static void OpenInBrowser(Uri uri)
    {
        if (uri.Scheme is "http" or "https")
        {
            Process.Start(new ProcessStartInfo(uri.AbsoluteUri) { UseShellExecute = true })?.Dispose();
        }
    }

    static string StatusPage(string title, string? detail)
    {
        string body = detail == null
            ? ""
            : $"<pre>{WebUtility.HtmlEncode(detail)}</pre><p class=\"log\">Server log: {WebUtility.HtmlEncode(ServerHost.LogFile)}</p>";
        return $$"""
            <!doctype html>
            <html lang="en"><head><meta charset="utf-8"><title>Disk Scout</title>
            <style>
              html, body { margin: 0; height: 100%; background: #101311; color: #e9eee8; font: 15px/1.5 "Segoe UI", sans-serif; }
              main { max-width: 640px; margin: 0 auto; padding: 18vh 28px 28px; }
              h1 { margin: 0 0 14px; font-size: 24px; font-weight: 600; color: #c5f36d; }
              pre { white-space: pre-wrap; font: 13px/1.5 "Cascadia Mono", Consolas, monospace; color: #c9d0c8;
                    background: #171b18; border: 1px solid #2a312c; border-radius: 8px; padding: 14px; }
              .log { color: #8d958d; font-size: 12px; }
            </style></head>
            <body><main><h1>{{WebUtility.HtmlEncode(title)}}</h1>{{body}}</main></body></html>
            """;
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        closing.Cancel();
        SavePlacement();
        base.OnFormClosing(e);
    }

    // ---------- window size and position, remembered between launches ----------

    sealed record Placement(int X, int Y, int Width, int Height, bool Maximized);

    void RestorePlacement()
    {
        Size = new Size(1180, 820);
        var area = Screen.PrimaryScreen?.WorkingArea ?? new Rectangle(0, 0, 1280, 860);
        Size = new Size(Math.Min(Width, area.Width), Math.Min(Height, area.Height));
        Location = new Point(area.Left + (area.Width - Width) / 2, area.Top + (area.Height - Height) / 2);
        try
        {
            var saved = JsonSerializer.Deserialize<Placement>(File.ReadAllText(WindowFile));
            if (saved == null)
            {
                return;
            }
            var bounds = new Rectangle(saved.X, saved.Y, Math.Max(saved.Width, MinimumSize.Width), Math.Max(saved.Height, MinimumSize.Height));
            // Only if the title bar would be on a screen that's still connected.
            var titleBar = new Rectangle(bounds.X + 40, bounds.Y, Math.Max(1, bounds.Width - 80), 30);
            if (Screen.AllScreens.Any(screen => screen.WorkingArea.IntersectsWith(titleBar)))
            {
                Bounds = bounds;
            }
            if (saved.Maximized)
            {
                WindowState = FormWindowState.Maximized;
            }
        }
        catch (Exception error) when (error is IOException or JsonException or UnauthorizedAccessException)
        {
            // First launch, or an unreadable file: keep the default size.
        }
    }

    void SavePlacement()
    {
        var bounds = WindowState == FormWindowState.Normal ? Bounds : RestoreBounds;
        var placement = new Placement(bounds.X, bounds.Y, bounds.Width, bounds.Height, WindowState == FormWindowState.Maximized);
        try
        {
            Directory.CreateDirectory(ServerHost.DataFolder);
            File.WriteAllText(WindowFile, JsonSerializer.Serialize(placement));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Not worth bothering anyone about.
        }
    }
}
