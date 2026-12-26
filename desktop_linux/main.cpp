// QUADREST for Linux: GTK 3 window with system identity, live CPU/RAM/disk and health checks. Read-only.
#include <gtk/gtk.h>
#include <sys/statvfs.h>
#include <ctime>
#include <string>
#include "diagnostics/checks.h"
#include "platform/os_info.h"
#include "telemetry/monitor.h"

using namespace quadrest;
namespace {
SystemMonitor* mon;
GtkWidget *live, *health, *bar[3];
GtkTextBuffer* history;
std::string lastFindings;

gboolean tick(gpointer) {
    const Snapshot s = mon->sample();
    struct statvfs f{};
    uint64_t total = 0, freeB = 0;
    if (statvfs("/", &f) == 0) { total = (uint64_t)f.f_blocks * f.f_frsize; freeB = (uint64_t)f.f_bavail * f.f_frsize; }
    const double values[3] = {s.cpuTotal, s.ramLoadPct, total ? 100.0 * (total - freeB) / total : 0};
    const char* names[3] = {"CPU", "Memory", "Disk /"};
    for (int i = 0; i < 3; ++i) {
        char t[48]; snprintf(t, sizeof t, "%s %.0f%%", names[i], values[i]);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar[i]), CLAMP(values[i] / 100.0, 0.0, 1.0));
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(bar[i]), t);
    }
    char t[128];
    snprintf(t, sizeof t, "RAM available: %.1f of %.1f GB     Disk free: %.1f GB", s.ramAvail / 1073741824.0, s.ramTotal / 1073741824.0, freeB / 1073741824.0);
    gtk_label_set_text(GTK_LABEL(live), t);
    std::string text, key;
    for (auto& d : diag::check(freeB, total, s.ramAvail, s.ramTotal)) { text += d.severity + ": " + d.title + "\n" + d.evidence + "\n" + d.action + "\n"; key += d.title + ";"; }
    gtk_label_set_text(GTK_LABEL(health), text.empty() ? "No disk space or memory warnings." : text.c_str());
    if (key != lastFindings) {   // history records changes only, so it never repeats itself
        lastFindings = key;
        char when[32]; const time_t now = time(nullptr); strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
        const std::string line = std::string(when) + "  " + (key.empty() ? "warnings cleared" : key) + "\n";
        GtkTextIter end; gtk_text_buffer_get_end_iter(history, &end);
        gtk_text_buffer_insert(history, &end, line.c_str(), -1);
    }
    return G_SOURCE_CONTINUE;
}
GtkWidget* add(GtkWidget* box, GtkWidget* w) { gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0); return w; }
GtkWidget* label(const std::string& t) { GtkWidget* l = gtk_label_new(t.c_str()); gtk_label_set_xalign(GTK_LABEL(l), 0); gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); return l; }
}  // namespace

int main(int argc, char** argv) {
    gtk_init(&argc, &argv);
    static SystemMonitor m; mon = &m; m.init(); m.prime();
    const platform::OsInfo os = platform::detectOsInfo();
    GtkWidget* win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win), "QUADREST");
    gtk_window_set_default_size(GTK_WINDOW(win), 560, 480);
    g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), nullptr);
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 18);
    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), box);
    gtk_container_add(GTK_CONTAINER(win), scroll);
    // "distributor-logo" is the logo of the running distribution, supplied by the desktop theme.
    add(box, gtk_image_new_from_icon_name("distributor-logo", GTK_ICON_SIZE_DIALOG));
    add(box, label(os.shortLine() + "\nKernel " + os.kernelVersion + "  |  Host " + os.hostname));
    for (auto& b : bar) { b = add(box, gtk_progress_bar_new()); gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(b), TRUE); }
    live = add(box, label(""));
    add(box, label("Health"));
    health = add(box, label(""));
    add(box, label("History (this session)"));
    GtkWidget* view = add(box, gtk_text_view_new());
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    history = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    tick(nullptr);
    g_timeout_add_seconds(2, tick, nullptr);
    gtk_widget_show_all(win);
    gtk_main();
    return 0;
}
