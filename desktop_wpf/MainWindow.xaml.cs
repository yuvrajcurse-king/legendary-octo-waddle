using System;
using System.IO;
using System.Net.NetworkInformation;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Forms.Integration;
using System.Windows.Threading;

namespace Quadrest
{
    public partial class MainWindow : Window
    {
        [StructLayout(LayoutKind.Sequential)]
        struct Snapshot { public double Cpu, RamPct; public ulong RamAvail, RamTotal; }
        const string Dll = "QuadrestEngine.dll";
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern int qr_init();
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern int qr_sample(out Snapshot s);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern void qr_os(byte[] buffer, int size);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] static extern void qr_shutdown();

        readonly DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };

        public MainWindow()
        {
            InitializeComponent();
            SearchPage.OpenPage += name => ShowPage(
                name == "Performance" ? PerformancePage : name == "Processes" ? ProcessesPage : name == "Health" ? HealthPage : name == "Optimizer" ? OptimizerPage : name == "Storage" ? StoragePage :
                name == "Network" ? NetworkPage : name == "Security" ? SecurityPage : name == "Software" ? SoftwarePage :
                name == "Export" ? ExportPage : name == "Settings" ? SettingsPage : (UIElement)DashboardPage);
            Loaded += (s, e) => { StartEngine(); adTimer.Tick += (a, b) => TryShowAd(); adTimer.Start(); if (ReadConsent() == "") AskAdConsent(); else TryShowAd(); };
            Closed += (s, e) => { timer.Stop(); try { OptimizerPage.RestoreOnClose(); qr_shutdown(); } catch (DllNotFoundException) { } };
        }

        void Dashboard_Click(object sender, RoutedEventArgs e) => ShowPage(DashboardPage);
        void Storage_Click(object sender, RoutedEventArgs e) => ShowPage(StoragePage);
        void Network_Click(object sender, RoutedEventArgs e) => ShowPage(NetworkPage);
        void Security_Click(object sender, RoutedEventArgs e) => ShowPage(SecurityPage);
        void Software_Click(object sender, RoutedEventArgs e) => ShowPage(SoftwarePage);
        void Export_Click(object sender, RoutedEventArgs e) => ShowPage(ExportPage);
        void Health_Click(object sender, RoutedEventArgs e) => ShowPage(HealthPage);
        void Optimizer_Click(object sender, RoutedEventArgs e) => ShowPage(OptimizerPage);
        void Search_Click(object sender, RoutedEventArgs e) => ShowPage(SearchPage);
        void Settings_Click(object sender, RoutedEventArgs e) => ShowPage(SettingsPage);
        void Performance_Click(object sender, RoutedEventArgs e) => ShowPage(PerformancePage);
        void Processes_Click(object sender, RoutedEventArgs e) => ShowPage(ProcessesPage);
        void ShowPage(UIElement page)
        {
            foreach (var p in new UIElement[] { DashboardPage, StoragePage, NetworkPage, SecurityPage, SoftwarePage, ExportPage, HealthPage, OptimizerPage, SearchPage, SettingsPage, PerformancePage, ProcessesPage })
                p.Visibility = p == page ? Visibility.Visible : Visibility.Collapsed;
        }

        void StartEngine()
        {
            try
            {
                if (qr_init() == 0) { OsText.Text = "Monitoring could not start."; return; }
                var b = new byte[512];
                qr_os(b, b.Length);
                OsText.Text = Encoding.UTF8.GetString(b).TrimEnd('\0');
                timer.Tick += (s, e) => Refresh();
                timer.Start();
            }
            catch (DllNotFoundException) { OsText.Text = "QuadrestEngine.dll is missing."; }
        }

        void Refresh()
        {
            if (qr_sample(out var s) == 0) return;
            OptimizerPage.Tick();
            HealthPage.Check(s.RamAvail, s.RamTotal);
            PerformancePage.Add(s.Cpu, s.RamPct);
            CpuBar.Value = s.Cpu;
            RamBar.Value = s.RamPct;
            CpuText.Text = $"CPU {s.Cpu:0}%";
            RamText.Text = $"Memory {s.RamPct:0}%  ({s.RamAvail / 1073741824.0:0.0} of {s.RamTotal / 1073741824.0:0.0} GB free)";
        }

        // Always on, all pages. ID comes from adsid.txt next to the EXE. Retries each minute until a request is made.
        bool adRequested;
        readonly DispatcherTimer adTimer = new DispatcherTimer { Interval = TimeSpan.FromMinutes(1) };
        static string ConsentFile => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "QUADREST", "ads_consent");
        static string ReadConsent() { try { return File.ReadAllText(ConsentFile); } catch (Exception) { return ""; } }
        internal void AskAdConsent()
        {
            var yes = MessageBox.Show(this, "QUADREST is free and can show banner ads from AdsJumbo.\n\nIf you agree, your PC connects to AdsJumbo, which may receive your IP address and device information. Privacy policy: adsjumbo.com/privacypolicy\n\nAllow ads? You can change this in Settings.",
                "Ads and your privacy", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes;
            try { Directory.CreateDirectory(Path.GetDirectoryName(ConsentFile)); File.WriteAllText(ConsentFile, yes ? "yes" : "no"); }
            catch (Exception) { }
            if (yes && ReadConsent() == "yes") { adTimer.Start(); if (adRequested) AdPanel.Visibility = Visibility.Visible; TryShowAd(); }
            else AdPanel.Visibility = Visibility.Collapsed;
        }
        static string ReadAdId()
        {
            try
            {
                var file = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "adsid.txt");
                if (File.Exists(file))
                {
                    var id = File.ReadAllText(file).Trim();
                    if (id.Length > 0) return id;
                }
            }
            catch (Exception) { }
            // Fallback keeps ads functional when adsid.txt is not packaged.
            return "3dopzobf44eq"; // built-in fallback; same as Win32 ads_id.h
        }

        void TryShowAd()
        {
            if (adRequested || ReadConsent() != "yes") { adTimer.Stop(); return; }
            try
            {
                if (!NetworkInterface.GetIsNetworkAvailable()) return;
                var id = ReadAdId();
                if (id.Length > 0) ShowBanner(id);
            }
            catch (Exception) { AdPanel.Visibility = Visibility.Collapsed; }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]   // so a missing ad DLL is caught by TryShowAd
        void ShowBanner(string id)
        {
            var banner = new AdsJumboWinForm.BannerAds();
            AdSlot.Content = new WindowsFormsHost { Child = banner, Width = 728, Height = 90 };
            banner.ShowAd(728, 90, id);
            adRequested = true;
            AdPanel.Visibility = Visibility.Visible;
        }
    }
}
