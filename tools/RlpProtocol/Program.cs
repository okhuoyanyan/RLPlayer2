using System;
using System.IO;
using System.Reflection;
using System.Windows.Forms;

[assembly: AssemblyTitle("RLPlayer · 网页 EQ 导入")]
[assembly: AssemblyProduct("RLPlayer")]

namespace Rla.RlpImporter
{
    internal sealed class PortablePreset
    {
        internal string Name { get; private set; }
        internal string PeqJson { get; private set; }
        internal int EnabledCount { get; private set; }
        internal double PreampDb { get; private set; }

        internal static PortablePreset Load(string[] args)
        {
            if (args == null || args.Length != 1)
                throw new InvalidDataException("请在 RLA 的 HTML 报告底部选择一条曲线。");
            RlpLinkCodec.Decode(args[0], out string name, out string peq);
            int n = LocalRlp.ValidatePeq(peq, out double pre);
            return new PortablePreset { Name = name, PeqJson = peq, EnabledCount = n, PreampDb = pre };
        }
    }

    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            try
            {
                var preset = PortablePreset.Load(args);
                Application.Run(new ImportForm(preset));
                return 0;
            }
            catch (Exception ex)
            {
                MessageBox.Show("未导入任何 EQ。\n\n" + ex.Message,
                    "RLPlayer · 无法打开调音链接", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return 1;
            }
        }
    }
}
