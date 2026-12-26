using System;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Windows;
using System.Windows.Controls;

namespace Quadrest
{
    public partial class NetworkView : UserControl
    {
        public NetworkView()
        {
            InitializeComponent();
            IsVisibleChanged += (s, e) => { if (IsVisible) Refresh(); };
        }

        void Refresh()
        {
            try
            {
                Adapters.ItemsSource = NetworkInterface.GetAllNetworkInterfaces()
                    .Where(n => n.NetworkInterfaceType != NetworkInterfaceType.Loopback)
                    .OrderByDescending(n => n.OperationalStatus == OperationalStatus.Up)
                    .Select(n =>
                    {
                        var p = n.GetIPProperties();
                        var ip = string.Join(", ", p.UnicastAddresses.Where(a => a.Address.AddressFamily == AddressFamily.InterNetwork).Select(a => a.Address));
                        var gw = string.Join(", ", p.GatewayAddresses.Select(a => a.Address));
                        var dns = string.Join(", ", p.DnsAddresses.Where(a => a.AddressFamily == AddressFamily.InterNetwork));
                        return $"{n.Name}  ({n.NetworkInterfaceType}, {n.OperationalStatus})\nIPv4: {Value(ip)}\nGateway: {Value(gw)}\nDNS: {Value(dns)}";
                    }).ToList();
            }
            catch (NetworkInformationException) { Result.Text = "Adapter details are not available."; }
        }

        static string Value(string s) => s.Length == 0 ? "Not available" : s;

        async void Test_Click(object sender, RoutedEventArgs e)
        {
            TestButton.IsEnabled = false;
            Result.Text = "Testing...";
            var dns = "failed";
            try { await Dns.GetHostEntryAsync("example.com"); dns = "OK"; }
            catch (SocketException) { }
            int got = 0; long total = 0;
            using (var ping = new Ping())
            {
                for (var i = 0; i < 5; i++)
                {
                    try
                    {
                        var r = await ping.SendPingAsync("1.1.1.1", 1500);
                        if (r.Status == IPStatus.Success) { got++; total += r.RoundtripTime; }
                    }
                    catch (PingException) { }
                }
            }
            Result.Text = got > 0 ? $"DNS: {dns}   Latency: {total / got} ms   Packet loss: {(5 - got) * 20}%" : $"DNS: {dns}   No ping reply (offline, or ping is blocked)";
            TestButton.IsEnabled = true;
        }
    }
}
