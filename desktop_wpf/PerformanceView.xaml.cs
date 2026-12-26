using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace Quadrest
{
    public partial class PerformanceView : UserControl
    {
        readonly Queue<double> cpu = new Queue<double>(), ram = new Queue<double>();

        public PerformanceView() { InitializeComponent(); }

        public void Add(double cpuPct, double ramPct)
        {
            Push(cpu, cpuPct); Push(ram, ramPct);
            CpuLine.Points = Points(cpu); RamLine.Points = Points(ram);
            CpuLabel.Text = $"CPU {cpuPct:0}%   (average {cpu.Average():0}%, max {cpu.Max():0}%)";
            RamLabel.Text = $"Memory {ramPct:0}%   (average {ram.Average():0}%, max {ram.Max():0}%)";
        }

        static void Push(Queue<double> q, double v) { q.Enqueue(v); while (q.Count > 60) q.Dequeue(); }

        static PointCollection Points(Queue<double> q) =>
            new PointCollection(q.Select((v, i) => new Point(i * 10, 100 - System.Math.Max(0, System.Math.Min(100, v)))));
    }
}
