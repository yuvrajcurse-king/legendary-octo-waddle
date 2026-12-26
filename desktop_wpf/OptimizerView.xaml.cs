using System;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;

namespace Quadrest
{
    public partial class OptimizerView : UserControl
    {
        [DllImport("QuadrestEngine.dll", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        static extern int qr_plan([Out] char[] buffer, int size);

        const string Dll = "QuadrestEngine.dll";
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern int qr_apply();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern int qr_restore();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern void qr_tick();

        public OptimizerView() { InitializeComponent(); }

        // Called by the main window on every monitoring tick.
        public void Tick() => qr_tick();
        public void RestoreOnClose() => qr_restore();

        void Apply_Click(object sender, RoutedEventArgs e)
        {
            var answer = MessageBox.Show("Apply the listed changes? Nothing is closed or deleted. They are undone by Restore defaults, when a program comes to the front, after the session time limit, or when this app closes.",
                "QUADREST", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No);
            if (answer != MessageBoxResult.Yes) return;
            var n = qr_apply();
            ApplyButton.IsEnabled = false;
            Status.Text = n >= 0 ? $"{n} change(s) active." : n == -2 ? "This PC has an organization policy. Use the Win32 app." : "Nothing applied. Restore first, then build a new plan.";
        }

        void Restore_Click(object sender, RoutedEventArgs e)
        {
            var left = qr_restore();
            Status.Text = left == 0 ? "All changes restored." : "Some changes could not be restored. Restart those programs.";
        }

        async void Build_Click(object sender, RoutedEventArgs e)
        {
            BuildButton.IsEnabled = false;
            Status.Text = "Measuring for a few seconds...";
            try
            {
                var buffer = new char[64 * 1024];
                var ok = await Task.Run(() => qr_plan(buffer, buffer.Length));
                Plan.ItemsSource = new string(buffer).Split(new[] { '\0' })[0].Split(new[] { '\n' }, StringSplitOptions.RemoveEmptyEntries);
                ApplyButton.IsEnabled = ok != 0;
                Status.Text = ok != 0 ? "Preview only. Nothing was changed." : "A plan could not be built.";
            }
            catch (DllNotFoundException) { Status.Text = "QuadrestEngine.dll is missing."; }
            BuildButton.IsEnabled = true;
        }
    }
}
