#if NET
#nullable disable
#endif
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Runtime.Serialization.Json;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;

namespace Rla.RlpImporter
{
    internal sealed class Slot
    {
        public string Id { get; internal set; }
        public bool Empty { get; internal set; }
        public string Name { get; internal set; }
        internal XmlElement Snapshot;
    }

    internal sealed class SlotList
    {
        public string Version { get; internal set; }
        public List<Slot> Slots { get; internal set; }
        internal int Port;
        internal HttpClient Client;
    }

    internal sealed class RlpNotRunningException : Exception
    {
        internal RlpNotRunningException() : base("未连接到本机 RLPlayer，请先打开播放器并等它启动完成。") { }
    }

    internal static class LocalRlp
    {
        private const int DefaultPort = 8899;
        private const string BankPath = "/api/workbench/eqpresets";
        private static readonly HttpClient Http = new HttpClient(new HttpClientHandler
        {
            AllowAutoRedirect = false, UseProxy = false, UseCookies = false
        })
        {
            Timeout = TimeSpan.FromSeconds(4), MaxResponseContentBufferSize = 512 * 1024
        };

        internal static async Task<SlotList> DetectAsync(CancellationToken ct)
        {
            try { return await ReadAsync(Http, DefaultPort, ct).ConfigureAwait(false); }
            catch (RlpNotRunningException)
            {
                ct.ThrowIfCancellationRequested();
                var ports = RunningPorts();
                if (ports.Count == 0) throw;
                if (ports.Count > 1)
                    throw new InvalidOperationException("检测到多个 RLPlayer 监听端口，请只保留要导入的播放器实例。");
                return await ReadAsync(Http, ports.Single(), ct).ConfigureAwait(false);
            }
        }

        // 只查 Windows 的 IPv4 监听表，不向未知端口发送探测请求。
        [DllImport("iphlpapi.dll")]
        private static extern uint GetExtendedTcpTable(IntPtr table, ref int size, bool sort,
            int family, int tableClass, int reserved);

        private static HashSet<int> RunningPorts()
        {
            var ports = new HashSet<int>();
            var pids = new HashSet<int>();
            foreach (var process in Process.GetProcessesByName("rtaweb"))
                using (process) pids.Add(process.Id);
            if (pids.Count == 0) return ports;

            const int ipv4 = 2, ownerPidListener = 3, rowBytes = 24;
            int size = 0;
            if (GetExtendedTcpTable(IntPtr.Zero, ref size, false, ipv4, ownerPidListener, 0) != 122)
                return ports;
            var buffer = Marshal.AllocHGlobal(size);
            try
            {
                if (GetExtendedTcpTable(buffer, ref size, false, ipv4, ownerPidListener, 0) != 0)
                    return ports;
                int count = Marshal.ReadInt32(buffer);
                for (int i = 0; i < count; i++)
                {
                    // MIB_TCPROW_OWNER_PID: state, localAddr, localPort, remoteAddr, remotePort, pid.
                    int offset = 4 + i * rowBytes;
                    int address = Marshal.ReadInt32(buffer, offset + 4);
                    if ((address != 0 && address != 0x0100007f) ||
                        !pids.Contains(Marshal.ReadInt32(buffer, offset + 20))) continue;
                    int port = (ushort)IPAddress.NetworkToHostOrder(Marshal.ReadInt16(buffer, offset + 8));
                    if (port != DefaultPort && port > 0) ports.Add(port);
                }
            }
            finally { Marshal.FreeHGlobal(buffer); }
            return ports;
        }

        internal static async Task<SlotList> ReadAsync(HttpClient client, int port, CancellationToken ct)
        {
            var ping = await RequestAsync(client, port, "/api/ping", null, ct).ConfigureAwait(false);
            if (Field(ping, "app", "string").InnerText != "RLPlayer") throw new RlpNotRunningException();
            string version = Field(ping, "version", "string").InnerText;
            if (!Version.TryParse(version.Trim().TrimStart('v', 'V'), out var parsed) ||
                parsed < new Version(3, 6, 24))
                throw new InvalidOperationException("仅保存 EQ 槽位需要 RLPlayer 3.6.24 或更高版本，请先升级播放器。");
            return new SlotList { Client = client, Port = port, Version = version,
                Slots = await ReadSlotsAsync(client, port, ct).ConfigureAwait(false) };
        }

        private static async Task<List<Slot>> ReadSlotsAsync(HttpClient client, int port, CancellationToken ct)
        {
            var bank = await RequestAsync(client, port, BankPath, null, ct).ConfigureAwait(false);
            var entries = Field(bank, "slots", "array");
            var slots = new Slot[16];
            foreach (XmlElement item in entries.ChildNodes)
            {
                var id = Field(item, "id", "string").InnerText;
                bool empty = Field(item, "empty", "boolean").InnerText == "true";
                Field(item, "peq", empty ? "null" : "object");
                if (!int.TryParse(id, NumberStyles.None, CultureInfo.InvariantCulture, out int index)
                    || index < 1 || index > 16 || index.ToString(CultureInfo.InvariantCulture) != id
                    || slots[index - 1] != null)
                    throw new InvalidOperationException("RLPlayer 返回的 EQ 槽位编号无效或重复，请重新检测。");
                slots[index - 1] = new Slot { Id = id, Empty = empty, Snapshot = item,
                    Name = Field(item, "name", "string").InnerText };
            }
            if (slots.Any(s => s == null))
                throw new InvalidOperationException("未能读到完整的 16 个 EQ 槽位，请重新检测。");
            return slots.ToList();
        }

        internal static async Task StoreAsync(SlotList list, Slot slot, string name, string peqJson, CancellationToken ct)
        {
            if (slot == null || !list.Slots.Contains(slot))
                throw new InvalidOperationException("请重新选择 EQ 槽位。");
            if (string.IsNullOrWhiteSpace(name) || name.Any(char.IsControl) || Encoding.UTF8.GetByteCount(name) > 140)
                throw new InvalidOperationException("预设名称不能为空、含控制字符或超过 140 字节，请缩短名称。");
            var expected = ParsePeq(peqJson, out _, out _);
            var current = await ReadAsync(list.Client, list.Port, ct).ConfigureAwait(false);
            if (current.Version != list.Version || current.Slots.Single(s => s.Id == slot.Id).Snapshot.OuterXml != slot.Snapshot.OuterXml)
                throw new InvalidOperationException("播放器版本或所选槽位内容已改变，未写入。请重新检测并确认槽位。");

            var fields = new Dictionary<string, string> { { "action", "store" }, { "apply", "0" },
                { "id", slot.Id }, { "name", name }, { "peq", peqJson } };
            ct.ThrowIfCancellationRequested();
            try
            {
                using (var form = new FormUrlEncodedContent(fields))
                    await RequestAsync(list.Client, list.Port, BankPath, form, ct).ConfigureAwait(false);
                var after = await ReadSlotsAsync(list.Client, list.Port, ct).ConfigureAwait(false);
                var saved = after.Single(s => s.Id == slot.Id);
                if (saved.Empty || saved.Name != name || !Matches(expected, saved.Snapshot["peq"], name))
                    throw new InvalidOperationException("读回的槽位名称或 EQ 参数与预期不一致。");
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
            catch (Exception ex)
            {
                throw new InvalidOperationException("无法确认保存结果，请先在 RLPlayer 中检查第 " + slot.Id +
                    " 个槽位，避免重复写入。" + ex.Message, ex);
            }
        }

        private static async Task<XmlElement> RequestAsync(HttpClient client, int port, string path,
            HttpContent body, CancellationToken ct)
        {
            var url = "http://127.0.0.1:" + port.ToString(CultureInfo.InvariantCulture) + path;
            try
            {
                using (var request = new HttpRequestMessage(body == null ? HttpMethod.Get : HttpMethod.Post, url))
                {
                    request.Content = body;
                    using (var response = await client.SendAsync(request, ct).ConfigureAwait(false))
                    {
                        if (!response.IsSuccessStatusCode && path == "/api/ping") throw new RlpNotRunningException();
                        if (!response.IsSuccessStatusCode)
                            throw new InvalidOperationException("RLPlayer 请求失败，HTTP " + (int)response.StatusCode + "。");
                        XmlElement result;
                        try { result = Parse(await response.Content.ReadAsByteArrayAsync().ConfigureAwait(false)); }
                        catch (InvalidOperationException) when (path == "/api/ping") { throw new RlpNotRunningException(); }
                        if (path == "/api/ping" && result["app"] == null) throw new RlpNotRunningException();
                        if (Field(result, "ok", "boolean").InnerText != "true")
                            throw new InvalidOperationException("RLPlayer 未完成请求。" + result["error"]?.InnerText);
                        return result;
                    }
                }
            }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
            { throw new InvalidOperationException("连接 RLPlayer 超时，请稍后重新检测。"); }
            catch (HttpRequestException) { throw new RlpNotRunningException(); }
        }

        private static XmlElement Parse(byte[] bytes)
        {
            try
            {
                using (var reader = JsonReaderWriterFactory.CreateJsonReader(bytes, new XmlDictionaryReaderQuotas()))
                {
                    var doc = new XmlDocument { XmlResolver = null };
                    doc.Load(reader);
                    if (doc.DocumentElement.GetAttribute("type") == "object") return doc.DocumentElement;
                }
            }
            catch (XmlException) { }
            throw new InvalidOperationException("无法读取 EQ 数据或播放器返回的信息，格式不正确。");
        }

        private static XmlElement Field(XmlElement parent, string key, string type)
        {
            var field = parent[key];
            if (field == null || field.GetAttribute("type") != type || parent.SelectNodes(key).Count != 1)
                throw new InvalidOperationException("EQ 数据或播放器返回的信息缺少有效的 " + key + " 字段。");
            return field;
        }

        private static double Number(XmlElement item, string key, double min, double max)
        {
            string value = Field(item, key, "number").InnerText;
            if (!Regex.IsMatch(value, @"\A-?(?:0|[1-9][0-9]*)(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?\z") ||
                !double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out double n) ||
                !(n >= min && n <= max))
                throw new InvalidOperationException("EQ 参数 " + key + " 超出播放器支持的范围。");
            return n;
        }

        internal static int ValidatePeq(string peqJson, out double preampDb)
        {
            ParsePeq(peqJson, out int enabled, out preampDb);
            return enabled;
        }

        private static XmlElement ParsePeq(string peqJson, out int enabled, out double preampDb)
        {
            var eq = Parse(Encoding.UTF8.GetBytes(peqJson));
            var bands = Field(eq, "bands", "array");
            // JSON 读取器会将首个 __type 键转为 XML 属性，不能只检查子节点个数。
            if (eq.HasAttribute("__type") || eq.ChildNodes.Count != 3 ||
                Field(eq, "bypass", "number").InnerText != "0" || bands.ChildNodes.Count != 20)
                throw new InvalidOperationException("需要包含 20 段且未旁路的 EQ 数据。");
            preampDb = Number(eq, "preamp", -24, 24);
            enabled = 0;
            int index = 0;
            foreach (XmlElement band in bands.ChildNodes)
            {
                string type = Field(band, "type", "string").InnerText;
                if (band.HasAttribute("__type") || band.ChildNodes.Count != 6 || (type != "PK" && type != "LS" && type != "HS") ||
                    Field(band, "i", "number").InnerText != (++index).ToString(CultureInfo.InvariantCulture))
                    throw new InvalidOperationException("EQ 频段的编号、类型或字段无效。");
                if (Field(band, "on", "boolean").InnerText == "true") enabled++;
                Number(band, "freq", 10, 20000);
                Number(band, "gain", -24, 24);
                Number(band, "q", 0.1, 20);
            }
            if (enabled == 0) throw new InvalidOperationException("没有已启用的 EQ 频段。");
            return eq;
        }

        private static bool Matches(XmlElement expected, XmlElement actual, string name)
        {
            if (actual["name"] != null && Field(actual, "name", "string").InnerText != name) return false;
            // RLA 写入 0，RLPlayer 会将其序列化为布尔值 false。
            if (actual["bypass"]?.GetAttribute("type") == "boolean")
            {
                if (Field(actual, "bypass", "boolean").InnerText != "false") return false;
            }
            else if (Field(actual, "bypass", "number").InnerText != "0") return false;
            if (Number(expected, "preamp", -24, 24) != Number(actual, "preamp", -24, 24)) return false;
            var bands = Field(actual, "bands", "array");
            if (bands.ChildNodes.Count != 20) return false;
            for (int i = 0; i < 20; i++)
            {
                var a = (XmlElement)expected["bands"].ChildNodes[i];
                var b = (XmlElement)bands.ChildNodes[i];
                if (a["i"].InnerText != Field(b, "i", "number").InnerText ||
                    a["on"].InnerText != Field(b, "on", "boolean").InnerText ||
                    a["type"].InnerText != Field(b, "type", "string").InnerText ||
                    Number(a, "freq", 10, 20000) != Number(b, "freq", 10, 20000) ||
                    Number(a, "gain", -24, 24) != Number(b, "gain", -24, 24) ||
                    Number(a, "q", 0.1, 20) != Number(b, "q", 0.1, 20)) return false;
            }
            return true;
        }
    }
}
