using System.Windows;

namespace Quadrest
{
    public partial class PrivacyPolicyWindow : Window
    {
        public static readonly string Policy = @"QUADREST Privacy Policy (last updated: 2026-12-26)

SUMMARY
QUADREST is a PC monitoring and optimization tool. Most data stays on your PC. Some features connect to the network only when you use them.

DATA STORED ON YOUR PC
- Monitoring data, settings, logs, reports, and optimizer undo journal are stored locally on your device (in the app's local data folder).
- You can open the data folder from Settings.

NETWORK / REMOTE (OPTIONAL, YOU TURN IT ON)
- Phone Remote is optional and turned on by you. When enabled, it shares your PC name, OS, and performance data with paired devices on your local network over unencrypted HTTP.
- To stop sharing, turn Phone Remote off.

ADVERTISING (WPF EDITION)
- QUADREST (WPF edition) is free and may show banner ads from AdsJumbo (RED KEY MANAGEMENT LTD.).
- When an ad is requested, your PC connects to AdsJumbo's servers, which may receive data such as your IP address and device or system information.
- QUADREST does not send AdsJumbo your files, your process list, or your reports.
- AdsJumbo privacy policy: https://adsjumbo.com/privacypolicy and https://adsjumbo.com/technology-privacy
- Ads are shown only after you agree. You can change your choice with ""Ad choices"" in Settings. After withdrawing, restart the app to unload the ad. When offline, no ad is requested.

OPTIMIZER / SYSTEM CHANGES
- Optimization actions are shown before they run and are applied only when you confirm. Reversible actions can be restored. QUADREST does not delete your personal files.

UNINSTALL / REMOVAL
- Uninstalling removes the app. Some local data files (settings/logs/reports) may remain in the local data folder; you can delete that folder manually.

CONTACT
- Support/contact: (add your support email/URL here before publishing).";

        public PrivacyPolicyWindow()
        {
            InitializeComponent();
            PolicyText.Text = Policy;
        }

        void Close_Click(object sender, RoutedEventArgs e) => Close();
    }
}
