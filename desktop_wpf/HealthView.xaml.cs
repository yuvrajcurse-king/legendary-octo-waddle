using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows.Controls;

namespace Quadrest
{
    public partial class HealthView : UserControl
    {
        static readonly string Folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "QUADREST");
        static readonly string HistoryFile = Path.Combine(Folder, "health_history.txt");
        string last = "";

        public HealthView()
        {
            InitializeComponent();
            IsVisibleChanged += (s, e) => { if (IsVisible) LoadHistory(); };
        }

        // Called on every monitoring tick. Same rules as engine/diagnostics/checks.h: 10% or less.
        public void Check(ulong ramAvail, ulong ramTotal)
        {
            var found = new List<string>();
            try
            {
                var c = new DriveInfo("C");
                var free = 100.0 * c.TotalFreeSpace / c.TotalSize;
                if (free <= 10) found.Add($"Low disk space: {free:0.0}% of C: is free. Remove files you no longer need.");
                if (ramTotal > 0 && 100.0 * ramAvail / ramTotal <= 10)
                    found.Add($"High memory pressure: {100.0 * ramAvail / ramTotal:0.0}% of RAM is available. Close apps you are not using.");
                Now.Text = found.Count == 0 ? "No low disk space or memory warnings." : string.Join("\n", found);

                var key = string.Join("; ", found.Select(f => f.Split(':')[0]));
                if (key == last) return;   // record changes only
                last = key;
                Directory.CreateDirectory(Folder);
                File.AppendAllText(HistoryFile, $"{DateTime.Now:yyyy-MM-dd HH:mm}  {(key.Length == 0 ? "warnings cleared" : key)}{Environment.NewLine}");
                if (IsVisible) LoadHistory();
            }
            catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
            {
                Now.Text = "Health information is not available: " + ex.Message;
            }
        }

        void LoadHistory()
        {
            try { History.ItemsSource = File.Exists(HistoryFile) ? File.ReadLines(HistoryFile).Reverse().Take(50).ToList() : new List<string>(); }
            catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException) { History.ItemsSource = null; }
        }
    }
}
