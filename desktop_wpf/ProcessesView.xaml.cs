using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Linq;
using System.Windows.Controls;
using System.Windows.Threading;

namespace Quadrest
{
    public partial class ProcessesView : UserControl
    {
        public class Item
        {
            public string Name { get; set; }
            public int Pid { get; set; }
            public double Cpu { get; set; }
            public double MemoryMb { get; set; }
        }
        readonly DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(3) };
        readonly Stopwatch clock = Stopwatch.StartNew();
        Dictionary<int, TimeSpan> before = new Dictionary<int, TimeSpan>();
        double lastMs;

        public ProcessesView()
        {
            InitializeComponent();
            timer.Tick += (s, e) => Refresh();
            IsVisibleChanged += (s, e) =>
            {
                if (IsVisible) { Refresh(); timer.Start(); } else timer.Stop();
            };
        }

        void Refresh()
        {
            var now = clock.Elapsed.TotalMilliseconds;
            var span = (now - lastMs) * Environment.ProcessorCount;
            var after = new Dictionary<int, TimeSpan>();
            var rows = new List<Item>();
            foreach (var p in Process.GetProcesses())
                using (p)
                {
                    try
                    {
                        var row = new Item { Name = p.ProcessName, Pid = p.Id, MemoryMb = p.WorkingSet64 / 1048576.0 };
                        rows.Add(row);
                        var t = p.TotalProcessorTime;   // protected processes refuse this; their CPU stays 0
                        after[p.Id] = t;
                        if (before.TryGetValue(p.Id, out var old) && span > 0) row.Cpu = Math.Max(0, (t - old).TotalMilliseconds / span * 100);
                    }
                    catch (Win32Exception) { }
                    catch (InvalidOperationException) { }
                }
            before = after; lastMs = now;

            var sort = Grid.Items.SortDescriptions.ToList();
            var column = Grid.Columns.FirstOrDefault(c => c.SortDirection != null);
            var direction = column?.SortDirection;
            Grid.ItemsSource = rows.OrderByDescending(r => r.MemoryMb).ToList();
            foreach (var d in sort) Grid.Items.SortDescriptions.Add(d);   // keep the user's chosen sort
            if (column != null) column.SortDirection = direction;
        }
    }
}
