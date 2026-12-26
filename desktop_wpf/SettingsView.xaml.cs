using System;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;

namespace Quadrest
{
    public partial class SettingsView : UserControl
    {
        [DllImport("QuadrestEngine.dll", CallingConvention = CallingConvention.Cdecl)] static extern int qr_get_mode();
        [DllImport("QuadrestEngine.dll", CallingConvention = CallingConvention.Cdecl)] static extern int qr_set_mode(int mode);
        bool loading;

public SettingsView()
        {
            InitializeComponent();
            Mode.ItemsSource = new[] { "Balanced", "Gaming", "Coding", "Video editing", "Heavy task" };
            IsVisibleChanged += (s, e) =>
            {
                if (!IsVisible) return;
                loading = true;
                try { Mode.SelectedIndex = qr_get_mode(); }
                catch (DllNotFoundException) { Status.Text = "QuadrestEngine.dll is missing."; }
                loading = false;
            };
        }

        void AdChoices_Click(object sender, System.Windows.RoutedEventArgs e) => (System.Windows.Window.GetWindow(this) as MainWindow)?.AskAdConsent();

        void Privacy_Click(object sender, RoutedEventArgs e)
        {
            var win = new PrivacyPolicyWindow { Owner = Window.GetWindow(this) };
            win.ShowDialog();
        }

        void Mode_Changed(object sender, SelectionChangedEventArgs e)
        {
            if (loading || Mode.SelectedIndex < 0) return;
            try { Status.Text = qr_set_mode(Mode.SelectedIndex) != 0 ? "Saved. Build a new plan to use it." : "Could not save."; }
            catch (DllNotFoundException) { Status.Text = "QuadrestEngine.dll is missing."; }
        }

        void Folder_Click(object sender, RoutedEventArgs e)
        {
            var folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "QUADREST");
            Directory.CreateDirectory(folder);
            Process.Start("explorer.exe", "\"" + folder + "\"");
        }
    }
}
