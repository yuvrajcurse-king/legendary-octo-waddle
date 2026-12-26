using System;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Windows.Controls;
using Microsoft.Win32;

namespace Quadrest
{
    public partial class SecurityView : UserControl
    {
        [DllImport("wscapi.dll")] static extern int WscGetSecurityProviderHealth(uint provider, out int health);

        public SecurityView()
        {
            InitializeComponent();
            IsVisibleChanged += (s, e) =>
            {
                if (!IsVisible) return;
                Rows.ItemsSource = Status();
            };
        }

        internal static string[] Status() => new[]
        {
            "Antivirus: " + Health(0x4), "Firewall: " + Health(0x1), "Automatic updates: " + Health(0x2),
            "User Account Control: " + Health(0x20), "Secure Boot: " + SecureBoot(), "BitLocker (C:): " + BitLocker()
        };

        static string Health(uint provider)
        {
            try
            {
                if (WscGetSecurityProviderHealth(provider, out var h) != 0) return "Not available";
                return h == 0 ? "Good" : h == 1 ? "Not monitored" : h == 3 ? "Snoozed" : "Needs attention";
            }
            catch (DllNotFoundException) { return "Not available"; }
        }

        static string SecureBoot()
        {
            try
            {
                var v = Registry.GetValue(@"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\SecureBoot\State", "UEFISecureBootEnabled", null);
                return v is int i ? (i != 0 ? "On" : "Off") : "Not available";
            }
            catch (System.Security.SecurityException) { return "Not available"; }
        }

        // Windows shell property; works without administrator rights on most systems.
        static string BitLocker()
        {
            try
            {
                var type = Type.GetTypeFromProgID("Shell.Application");
                var shell = Activator.CreateInstance(type);
                var folder = type.InvokeMember("NameSpace", BindingFlags.InvokeMethod, null, shell, new object[] { @"C:\" });
                var self = folder.GetType().InvokeMember("Self", BindingFlags.GetProperty, null, folder, null);
                var v = self.GetType().InvokeMember("ExtendedProperty", BindingFlags.InvokeMethod, null, self, new object[] { "System.Volume.BitLockerProtection" });
                var n = v == null ? 0 : Convert.ToInt32(v);
                return n == 1 ? "On" : n == 2 ? "Off" : n == 3 ? "Encrypting" : n == 4 ? "Decrypting" : n == 5 ? "Suspended" : "Not available";
            }
            catch (Exception) { return "Not available"; }
        }
    }
}
