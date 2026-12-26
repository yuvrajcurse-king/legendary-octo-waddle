using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows.Controls;
using Microsoft.Win32;

namespace Quadrest
{
    public partial class SoftwareView : UserControl
    {
        public SoftwareView()
        {
            InitializeComponent();
            IsVisibleChanged += (s, e) =>
            {
                if (!IsVisible) return;
                Apps.ItemsSource = InstalledApps();
                Startup.ItemsSource = StartupApps();
            };
        }

        static IEnumerable<RegistryKey> Roots()
        {
            yield return RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
            yield return RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry32);
            yield return RegistryKey.OpenBaseKey(RegistryHive.CurrentUser, RegistryView.Default);
        }

        internal static List<string> InstalledApps()
        {
            var list = new List<string>();
            foreach (var root in Roots())
                using (root)
                using (var key = root.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall"))
                {
                    if (key == null) continue;
                    foreach (var name in key.GetSubKeyNames())
                    {
                        try
                        {
                            using (var app = key.OpenSubKey(name))
                            {
                                var title = app?.GetValue("DisplayName") as string;
                                if (string.IsNullOrEmpty(title) || app.GetValue("SystemComponent") is int c && c != 0 || app.GetValue("ParentKeyName") != null) continue;
                                list.Add($"{title}   {app.GetValue("DisplayVersion")}   {app.GetValue("Publisher")}");
                            }
                        }
                        catch (System.Security.SecurityException) { }
                    }
                }
            return list.Distinct().OrderBy(x => x, StringComparer.CurrentCultureIgnoreCase).ToList();
        }

        static List<string> StartupApps()
        {
            var list = new List<string>();
            foreach (var root in Roots())
                using (root)
                using (var key = root.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run"))
                {
                    if (key == null) continue;
                    foreach (var name in key.GetValueNames()) list.Add($"{name}   {key.GetValue(name)}");
                }
            return list.Distinct().OrderBy(x => x).ToList();
        }
    }
}
