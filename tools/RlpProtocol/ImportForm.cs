using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Rla.RlpImporter
{
    internal sealed class ImportForm : Form
    {
        private static readonly Color Navy = Color.FromArgb(11, 21, 35);
        private static readonly Color Card = Color.FromArgb(22, 38, 56);
        private static readonly Color Edge = Color.FromArgb(47, 68, 89);
        private static readonly Color Ink = Color.FromArgb(237, 245, 253);
        private static readonly Color Muted = Color.FromArgb(163, 185, 207);
        private static readonly Color Mint = Color.FromArgb(103, 232, 197);
        private static readonly Color Amber = Color.FromArgb(255, 208, 130);

        private readonly PortablePreset preset;
        private readonly ToolTip tips = new ToolTip();
        private readonly CancellationTokenSource lifetime = new CancellationTokenSource();
        private readonly Panel page = new Panel(), grid = new Panel();
        private readonly Label connection, hint, heading;
        private readonly TextBox nameBox;
        private readonly Button retry, close, import;
        private readonly SlotButton[] cells = new SlotButton[16];
        private SlotList current;
        private Slot selected;
        private bool detecting, writing, finished;

        internal ImportForm(PortablePreset preset)
        {
            this.preset = preset;
            SuspendLayout();
            Text = "RLPlayer  ·  从检测报告导入 EQ";
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            Font = new Font("Microsoft YaHei UI", 10);
            BackColor = Navy;
            ForeColor = Ink;
            StartPosition = FormStartPosition.CenterScreen;
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            AutoScroll = true;
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = page.Size = new Size(688, 562);
            Controls.Add(page);

            Label title = Caption(page, "导入 EQ 到 RLPlayer", 24, 15, 346, 36, Ink);
            title.Font = new Font(Font.FontFamily, 16, FontStyle.Bold);
            connection = Caption(page, "正在连接本机播放器…", 370, 18, 294, 30, Mint);
            connection.TextAlign = ContentAlignment.MiddleRight;
            Caption(page, "网页方案    /    " + preset.EnabledCount + " 段 EQ 已启用     ·     前置增益 " +
                preset.PreampDb.ToString("+0.0;-0.0;0.0") + " dB", 24, 53, 640, 26, Muted);
            Caption(page, "预设名称", 24, 92, 84, 30, Ink);
            var field = Add(page, new Panel { BackColor = Card }, 110, 88, 554, 38);
            nameBox = Add(field, new TextBox {
                AccessibleName = "预设名称", BackColor = Card, ForeColor = Ink,
                MaxLength = 64, BorderStyle = BorderStyle.None, Text = preset.Name
            }, 10, 9, 534, 23);
            nameBox.TextChanged += (s, e) => { if (current != null && !writing) UpdateChoice(); };

            heading = Caption(page, "正在读取 EQ 槽位…", 24, 139, 640, 30, Ink);
            Add(page, grid, 24, 176, 640, 264);
            grid.Visible = false;
            for (int i = 0; i < cells.Length; i++)
            {
                var cell = Add(grid, new SlotButton(), i % 4 * 162, i / 4 * 68, 154, 60);
                cell.Click += (s, e) => { selected = cell.Value; UpdateChoice(); };
                cells[i] = cell;
            }

            hint = Caption(page, "", 24, 446, 640, 52, Muted);
            retry = ActionButton(page, "重新检测", 24, 504, 120);
            retry.Click += async (s, e) => await DetectAsync();
            close = ActionButton(page, "关闭", 390, 504, 98);
            close.Click += (s, e) => Close();
            CancelButton = close;
            import = ActionButton(page, "导入 EQ", 500, 504, 164, true);
            import.Enabled = false;
            import.Click += async (s, e) => await SaveAsync();
            ResumeLayout(true);
        }

        protected override void OnLoad(EventArgs e)
        {
            base.OnLoad(e);
            var area = Screen.FromControl(this).WorkingArea;
            int w = Math.Min(area.Width, Width + (Height > area.Height ? SystemInformation.VerticalScrollBarWidth : 0));
            int h = Math.Min(area.Height, Height + (Width > area.Width ? SystemInformation.HorizontalScrollBarHeight : 0));
            Bounds = new Rectangle(area.Left + (area.Width - w) / 2, area.Top + (area.Height - h) / 2, w, h);
        }

        protected override async void OnShown(EventArgs e)
        {
            base.OnShown(e);
            if (current == null && !IsDisposed) await DetectAsync();
        }

        private static T Add<T>(Control parent, T child, int x, int y, int w, int h) where T : Control
        {
            child.SetBounds(x, y, w, h);
            parent.Controls.Add(child);
            return child;
        }

        private static Label Caption(Control parent, string text, int x, int y, int w, int h, Color color)
        {
            return Add(parent, new Label { Text = text, ForeColor = color, AutoEllipsis = true,
                TextAlign = ContentAlignment.MiddleLeft, UseMnemonic = false }, x, y, w, h);
        }

        private static Button ActionButton(Control parent, string text, int x, int y, int width, bool primary = false)
        {
            var button = Add(parent, new Button {
                Text = text, FlatStyle = FlatStyle.Flat, BackColor = primary ? Mint : Card,
                ForeColor = primary ? Navy : Ink, Cursor = Cursors.Hand
            }, x, y, width, 38);
            button.FlatAppearance.BorderColor = primary ? Mint : Edge;
            button.FlatAppearance.MouseOverBackColor = primary ? Color.Aquamarine : Edge;
            return button;
        }

        private void Notice(string text, Color color)
        {
            hint.Text = text;
            hint.ForeColor = color;
            tips.SetToolTip(hint, text);
        }

        private async Task DetectAsync()
        {
            if (detecting || writing || finished || IsDisposed) return;
            detecting = true;
            var ct = lifetime.Token;
            current = null;
            selected = null;
            retry.Enabled = import.Enabled = grid.Visible = import.Visible = false;
            connection.Text = "正在连接…";
            heading.Text = "正在读取本机 RLPlayer 的 EQ 槽位…";
            Notice("确认预设名称后，请选择一个槽位。", Muted);
            try
            {
                var wait = Stopwatch.StartNew();
                bool started = false;
                while (true)
                {
                    try
                    {
                        var list = await LocalRlp.DetectAsync(ct);
                        ct.ThrowIfCancellationRequested();
                        ShowSlots(list);
                        return;
                    }
                    catch (RlpNotRunningException)
                    {
                        ct.ThrowIfCancellationRequested();
                        if (!started)
                        {
                            // No URI input is used for the executable, arguments, port or working directory.
                            string dir = AppDomain.CurrentDomain.BaseDirectory;
                            string exe = Path.Combine(dir, "RLPlayer.exe");
                            if (!File.Exists(exe)) throw new FileNotFoundException("请完整解压 RLPlayer，并在新目录中启动一次播放器。");
                            using (var player = Process.Start(new ProcessStartInfo(exe) {
                                WorkingDirectory = dir, UseShellExecute = false
                            }))
                            {
                                if (player == null) throw new InvalidOperationException("播放器未能启动。");
                            }
                            started = true;
                            heading.Text = "已启动 RLPlayer，正在等待播放器就绪…";
                        }
                        if (wait.Elapsed.TotalSeconds >= 25)
                            throw new InvalidOperationException("请等待播放器启动完成，然后点「重新检测」。");
                        await Task.Delay(750, ct);
                    }
                }
            }
            catch (Exception ex)
            {
                if (ct.IsCancellationRequested) return;
                connection.Text = "尚未连接";
                heading.Text = "无法读取 EQ，请检查本机 RLPlayer。";
                Notice(ex.Message, Amber);
            }
            finally
            {
                detecting = false;
                if (!ct.IsCancellationRequested) retry.Enabled = true;
            }
        }

        internal void ShowSlots(SlotList list)
        {
            if (list == null || list.Slots == null || list.Slots.Count != cells.Length)
                throw new InvalidOperationException("播放器未返回完整的 16 个 EQ 槽位，请重新检测。");
            current = list;
            selected = null;
            connection.Text = "已连接   ·   RLPlayer " + list.Version;
            heading.Text = "选择 EQ 槽位     /     " + list.Slots.Count(slot => slot.Empty) + " 个空位";
            for (int i = 0; i < cells.Length; i++)
            {
                var cell = cells[i];
                cell.Value = list.Slots[i];
                cell.AccessibleName = "槽位 " + Number(cell.Value) + "，" + Description(cell.Value);
                tips.SetToolTip(cell, cell.AccessibleName);
            }
            grid.Visible = import.Visible = true;
            UpdateChoice();
        }

        private static string Number(Slot slot) { return slot.Id.PadLeft(2, '0'); }
        private static string Description(Slot slot)
        {
            return slot.Empty ? "空位" : (string.IsNullOrWhiteSpace(slot.Name) ? "未命名预设" : slot.Name);
        }

        private void UpdateChoice()
        {
            foreach (var cell in cells)
            {
                cell.Chosen = cell.Value == selected;
                cell.Invalidate();
            }
            string error = NameError();
            import.Enabled = selected != null && error == null;
            import.Text = selected == null ? "导入 EQ" : "导入到 " + Number(selected) + " 号";
            if (error != null) Notice(error, Amber);
            else if (selected == null) Notice("请核对来源，选择一个槽位后点「导入」。已有预设会在覆盖前再次确认。", Muted);
            else if (!selected.Empty) Notice("将替换 " + Number(selected) + " 号的「" + Description(selected) + "」。写入前会再次确认。", Amber);
            else Notice("仅写入所选空位，其他槽位和当前 A–D 配置组保持不变。", Muted);
        }

        private string NameError()
        {
            string name = nameBox.Text;
            if (string.IsNullOrWhiteSpace(name)) return "请填写预设名称。";
            if (name.Any(char.IsControl)) return "名称中不能包含换行、制表符等控制字符。";
            if (name.Length > 64 || System.Text.Encoding.UTF8.GetByteCount(name.Trim()) > 140)
                return "名称太长，请缩短至 64 个字符以内（纯中文最多 46 个汉字）。";
            return null;
        }

        private async Task SaveAsync()
        {
            if (finished) { Close(); return; }
            if (writing || detecting || current == null || selected == null) return;
            string name = nameBox.Text.Trim();
            if (NameError() != null) return;
            string number = Number(selected);
            if (!selected.Empty && MessageBox.Show(this,
                "要用「" + name + "」替换 " + number + " 号的「" + Description(selected) +
                "」吗？\r\n\r\n原预设会被覆盖，无法在这里撤销。其他槽位和 A–D 配置组保持不变。",
                "确认覆盖 EQ 预设", MessageBoxButtons.YesNo, MessageBoxIcon.Warning,
                MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;

            writing = true;
            nameBox.ReadOnly = true;
            grid.Enabled = retry.Enabled = import.Enabled = close.Enabled = false;
            Notice("正在写入并核对 " + number + " 号槽位，请稍候…", Mint);
            var ct = lifetime.Token;
            try
            {
                await LocalRlp.StoreAsync(current, selected, name, preset.PeqJson, ct);
                if (ct.IsCancellationRequested) return;
                finished = true;
                close.Visible = retry.Visible = false;
                var savedCell = cells.First(c => c.Value == selected);
                savedCell.SavedName = name;
                savedCell.AccessibleName = number + " 号已导入「" + name + "」";
                tips.SetToolTip(savedCell, savedCell.AccessibleName);
                savedCell.Invalidate();
                heading.Text = "已导入并核对 " + number + " 号槽位";
                Notice("在 RLPlayer 的 EQ 列表中选择 " + number + " 号即可加载。A–D 配置组未改动。", Mint);
                nameBox.Text = name;
                import.Text = "完成";
                import.Enabled = true;
                AcceptButton = CancelButton = import;
                import.Focus();
            }
            catch (Exception ex)
            {
                if (ct.IsCancellationRequested) return;
                current = null;
                grid.Visible = import.Visible = false;
                nameBox.ReadOnly = false;
                retry.Enabled = grid.Enabled = close.Enabled = true;
                heading.Text = "未能确认导入结果。请重新检测，核对槽位后再试。";
                Notice(ex.Message, Amber);
            }
            finally { writing = false; }
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            base.OnFormClosing(e);
            if (writing && e.CloseReason == CloseReason.UserClosing) e.Cancel = true;
            if (!e.Cancel) lifetime.Cancel();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing && !IsDisposed)
            {
                lifetime.Cancel();
                lifetime.Dispose();
                tips.Dispose();
            }
            base.Dispose(disposing);
        }

        private sealed class SlotButton : Button
        {
            internal Slot Value;
            internal bool Chosen;
            internal string SavedName;
            private bool hover;

            internal SlotButton()
            {
                Cursor = Cursors.Hand;
                FlatStyle = FlatStyle.Flat;
                DoubleBuffered = true;
            }

            protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); hover = true; Invalidate(); }
            protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); hover = false; Invalidate(); }

            protected override void OnPaint(PaintEventArgs e)
            {
                if (Value == null) return;
                var g = e.Graphics;
                g.Clear(Chosen ? Color.FromArgb(17, 62, 65) : hover && Enabled ? Edge : Card);
                int pad = Width / 13;
                using (var pen = new Pen(Chosen ? Mint : Edge, Chosen ? 2 : 1))
                    g.DrawRectangle(pen, 1, 1, Width - 2, Height - 2);
                const TextFormatFlags flags = TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine |
                    TextFormatFlags.EndEllipsis | TextFormatFlags.VerticalCenter;
                var upper = new Rectangle(pad, 2, Width - 2 * pad, Height / 2);
                TextRenderer.DrawText(g, Number(Value), Font, upper, Chosen ? Mint : Muted, flags);
                if (Chosen) TextRenderer.DrawText(g, SavedName == null ? "已选" : "已导入", Font, upper, Mint, flags | TextFormatFlags.Right);
                var lower = new Rectangle(pad, Height / 2 - 2, upper.Width, Height / 2);
                TextRenderer.DrawText(g, SavedName ?? Description(Value), Font, lower, Value.Empty && SavedName == null ? Muted : Ink, flags);
                if (Focused && ShowFocusCues)
                    ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(ClientRectangle, -4, -4), Ink, Navy);
            }
        }
    }
}
