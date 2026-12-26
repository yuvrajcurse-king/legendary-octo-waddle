using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace Quadrest
{
    public partial class StorageView : UserControl
    {
        const string Dll = "QuadrestEngine.dll";
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern void qr_scan_reset();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern void qr_scan_cancel();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern ulong qr_scan_seen();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        static extern int qr_scan(string path, [Out] char[] buffer, int size);

        public StorageView() { InitializeComponent(); }

        async void Scan_Click(object sender, RoutedEventArgs e)
        {
            var progress = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
            try
            {
                string path;
                using (var dialog = new System.Windows.Forms.FolderBrowserDialog())
                {
                    if (dialog.ShowDialog() != System.Windows.Forms.DialogResult.OK) return;
                    path = dialog.SelectedPath;
                }
                ScanButton.IsEnabled = false;
                CancelButton.IsEnabled = true;
                qr_scan_reset();
                progress.Tick += (s, a) => Status.Text = $"Scanning... {qr_scan_seen()} files";
                progress.Start();
                var buffer = new char[512 * 1024];
                var ok = await Task.Run(() => qr_scan(path, buffer, buffer.Length));
                progress.Stop();
                if (ok == 0) { Status.Text = "The scan failed."; return; }
                Show(new string(buffer).TrimEnd('\0'));
            }
            catch (DllNotFoundException) { Status.Text = "QuadrestEngine.dll is missing."; }
            finally
            {
                progress.Stop();
                ScanButton.IsEnabled = true;
                CancelButton.IsEnabled = false;
            }
        }

        void Show(string result)
        {
            var folders = new List<string>(); var files = new List<string>();
            var dups = new List<string>(); var types = new List<string>();
            foreach (var line in result.Split(new[] { '\n' }, StringSplitOptions.RemoveEmptyEntries))
            {
                var p = line.Split(new[] { '\t' }, 3);
                if (p.Length < 3 || !ulong.TryParse(p[1], out var bytes)) continue;
                var row = $"{Size(bytes),10}   {p[2]}";
                if (p[0] == "S") Status.Text = $"{Size(bytes)} in {p[2]}";
                else if (p[0] == "F") folders.Add(row);
                else if (p[0] == "L") files.Add(row);
                else if (p[0] == "D") dups.Add(row);
                else types.Add(row);
            }
            FolderList.ItemsSource = folders; FileList.ItemsSource = files;
            DupList.ItemsSource = dups; TypeList.ItemsSource = types;
        }

        static string Size(ulong n) => n >= 1UL << 30 ? $"{n / 1073741824.0:0.00} GB" : $"{n / 1048576.0:0.0} MB";

        void Cancel_Click(object sender, RoutedEventArgs e) => qr_scan_cancel();
    }
}
