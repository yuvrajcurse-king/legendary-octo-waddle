using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace Quadrest
{
    public partial class ExportView : UserControl
    {
        struct Row { public string Section, Name, Value; }
        static readonly string[] Names = { "System", "Hardware", "Storage", "Network", "Security", "Software" };

        public ExportView()
        {
            InitializeComponent();
            foreach (var n in Names) Sections.Children.Add(new CheckBox { Content = n, IsChecked = true, Foreground = System.Windows.Media.Brushes.White, Margin = new Thickness(0, 0, 16, 0) });
        }

        List<Row> Build()
        {
            var on = Sections.Children.Cast<CheckBox>().Where(c => c.IsChecked == true).Select(c => (string)c.Content).ToList();
            var rows = new List<Row>();
            void Add(string s, string n, object v) => rows.Add(new Row { Section = s, Name = n, Value = Convert.ToString(v) });
            if (on.Contains("System")) { Add("System", "Windows", Environment.OSVersion.Version); Add("System", "64-bit", Environment.Is64BitOperatingSystem); }
            if (on.Contains("Hardware"))
            {
                Add("Hardware", "CPU", Registry.GetValue(@"HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0", "ProcessorNameString", "Not available"));
                Add("Hardware", "Logical processors", Environment.ProcessorCount);
            }
            if (on.Contains("Storage"))
                foreach (var d in DriveInfo.GetDrives().Where(d => d.DriveType == DriveType.Fixed && d.IsReady))
                    Add("Storage", d.Name, $"{d.TotalFreeSpace / 1073741824.0:0.0} GB free of {d.TotalSize / 1073741824.0:0.0} GB");
            if (on.Contains("Network"))
                foreach (var n in NetworkInterface.GetAllNetworkInterfaces().Where(n => n.NetworkInterfaceType != NetworkInterfaceType.Loopback))
                    Add("Network", n.Name, $"{n.NetworkInterfaceType}, {n.OperationalStatus}");
            if (on.Contains("Security"))
                foreach (var line in SecurityView.Status())
                {
                    var p = line.Split(new[] { ": " }, 2, StringSplitOptions.None);
                    Add("Security", p[0], p[1]);
                }
            if (on.Contains("Software"))
                foreach (var a in SoftwareView.InstalledApps()) Add("Software", "App", a);
            return rows;
        }

        void Save_Click(object sender, RoutedEventArgs e)
        {
            var dialog = new SaveFileDialog { FileName = "quadrest_report", Filter = "Text|*.txt|JSON|*.json|HTML|*.html|CSV|*.csv" };
            if (dialog.ShowDialog() != true) return;
            try
            {
                File.WriteAllText(dialog.FileName, Render(Build(), dialog.FilterIndex), new UTF8Encoding(false));
                Status.Text = "Report saved.";
            }
            catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is NetworkInformationException)
            {
                Status.Text = "Could not save the report: " + ex.Message;
            }
        }

        static string Render(List<Row> rows, int format)
        {
            if (format == 2)
                return "[\n" + string.Join(",\n", rows.Select(r => $"  {{\"section\": {Json(r.Section)}, \"name\": {Json(r.Name)}, \"value\": {Json(r.Value)}}}")) + "\n]\n";
            if (format == 3)
                return "<!doctype html><meta charset=\"utf-8\"><title>QUADREST report</title><h1>QUADREST report</h1>" +
                    string.Concat(rows.Select(r => $"<div>{WebUtility.HtmlEncode(r.Section)} | <b>{WebUtility.HtmlEncode(r.Name)}:</b> {WebUtility.HtmlEncode(r.Value)}</div>"));
            if (format == 4)
                return "section,name,value\n" + string.Concat(rows.Select(r => $"{Csv(r.Section)},{Csv(r.Name)},{Csv(r.Value)}\n"));
            return string.Concat(rows.Select(r => $"[{r.Section}] {r.Name}: {r.Value}\r\n"));
        }

        static string Json(string s) => "\"" + string.Concat((s ?? "").Select(c => c == '"' || c == '\\' ? "\\" + c : c < ' ' ? $"\\u{(int)c:x4}" : c.ToString())) + "\"";

        static string Csv(string s)
        {
            s = s ?? "";
            if (s.Length > 0 && "=+-@\t\r".IndexOf(s[0]) >= 0) s = "'" + s;   // no spreadsheet formulas
            return "\"" + s.Replace("\"", "\"\"") + "\"";
        }
    }
}
