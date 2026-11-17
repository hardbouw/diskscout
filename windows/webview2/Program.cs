using System.Diagnostics;

namespace DiskScout;

static class Program
{
    [STAThread]
    static void Main()
    {
        // One window at a time: a second launch brings the open window to the front.
        using var mutex = new Mutex(true, @"Local\DiskScout.Windows", out bool firstInstance);
        if (!firstInstance)
        {
            ActivateOpenWindow();
            return;
        }

        ApplicationConfiguration.Initialize();
        Application.Run(new MainForm());
    }

    static void ActivateOpenWindow()
    {
        using var current = Process.GetCurrentProcess();
        foreach (var process in Process.GetProcessesByName(current.ProcessName))
        {
            using (process)
            {
                if (process.Id == current.Id || process.MainWindowHandle == IntPtr.Zero)
                {
                    continue;
                }
                NativeMethods.BringToFront(process.MainWindowHandle);
                return;
            }
        }
    }
}
