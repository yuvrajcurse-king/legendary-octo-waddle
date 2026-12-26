using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Windows.Controls;
using System.Windows.Input;

namespace Quadrest
{
    public partial class SearchView : UserControl
    {
        static readonly string[] Pages = { "Dashboard", "Performance", "Processes", "Health", "Optimizer", "Storage", "Network", "Security", "Software", "Export", "Settings" };
        List<Tuple<string, string>> items = new List<Tuple<string, string>>();   // text, page
        public event Action<string> OpenPage;

        public SearchView()
        {
            InitializeComponent();
            IsVisibleChanged += (s, e) =>
            {
                if (!IsVisible) return;
                items = Pages.Select(p => Tuple.Create("Page: " + p, p))
                    .Concat(SoftwareView.InstalledApps().Select(a => Tuple.Create("App: " + a, "Software")))
                    .Concat(Process.GetProcesses().Select(p => p.ProcessName).Distinct().Select(n => Tuple.Create("Process: " + n, "Processes")))
                    .ToList();
                Filter();
                Query.Focus();
            };
        }

        void Query_Changed(object sender, TextChangedEventArgs e) => Filter();

        void Filter()
        {
            var q = Query.Text.Trim();
            Results.ItemsSource = q.Length == 0 ? null : items.Where(i => i.Item1.IndexOf(q, StringComparison.CurrentCultureIgnoreCase) >= 0).Take(100).ToList();
            Results.DisplayMemberPath = "Item1";
        }

        void Results_Open(object sender, MouseButtonEventArgs e)
        {
            if (Results.SelectedItem is Tuple<string, string> hit) OpenPage?.Invoke(hit.Item2);
        }
    }
}
