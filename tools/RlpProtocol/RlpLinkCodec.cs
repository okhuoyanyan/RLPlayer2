// Shared by RLA and the independently distributed Windows RLPlayerEQ handler.
// v1 uses fixed-width little-endian integers. No paths, commands, ports or slot IDs.
using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace Rla.RlpImporter
{
    internal static class RlpLinkCodec
    {
        private const string Prefix = "rlplayer://import-eq/v1/";
        private const int HashSize = 32;
        private const int FixedBytes = 1 + 4 + 20 * 13 + HashSize;
        private static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);
        private static readonly string[] Types = { "PK", "LS", "HS" };

        internal struct Band
        {
            internal bool On { get; set; }
            internal string Type { get; set; }
            internal double Freq { get; set; }
            internal double Gain { get; set; }
            internal double Q { get; set; }
        }

        private static InvalidDataException Invalid() =>
            new InvalidDataException("调音链接不完整、版本不受支持或参数无效。请重新打开原始报告。");

        private static void ValidateName(string name)
        {
            PresetResource.CheckName(name);
            if (name != name.Trim() || name.Any(c => char.GetUnicodeCategory(c) == UnicodeCategory.Format))
                throw Invalid();
        }

        private static int Units(double value, int scale, double min, double max)
        {
            if (!(value >= min && value <= max)) throw Invalid();
            return checked((int)Math.Round(value * scale));
        }

        private static string Token(byte[] bytes) =>
            Convert.ToBase64String(bytes).TrimEnd('=').Replace('+','-').Replace('/','_');

        internal static string Encode(string name, double preamp, Band[] bands)
        {
            ValidateName(name);
            if (bands == null || bands.Length != 20 || !bands.Any(x => x.On)) throw Invalid();
            var title = Utf8.GetBytes(name);
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write((byte)title.Length);
                writer.Write(title);
                writer.Write(Units(preamp, 1000, -24, 0));
                foreach (var b in bands)
                {
                    int type = Array.IndexOf(Types, b.Type);
                    if (type < 0) throw Invalid();
                    writer.Write((byte)(type + (b.On ? 4 : 0)));
                    writer.Write(Units(b.Freq, 1000, 10, 20000));
                    writer.Write(Units(b.Gain, 1000, -24, 24));
                    writer.Write(Units(b.Q, 10000, .1, 20));
                }
                // Detect truncation/corruption. This is not a publisher signature.
                using (var hash = SHA256.Create()) writer.Write(hash.ComputeHash(stream.ToArray()));
                return Prefix + Token(stream.ToArray());
            }
        }

        internal static void Decode(string uri, out string name, out string peq)
        {
            if (string.IsNullOrEmpty(uri) || uri.Length > 620 ||
                !uri.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase)) throw Invalid();
            string value = uri.Substring(Prefix.Length);
            if (value.Length < 398 || value.Length % 4 == 1 ||
                value.Any(c => !(c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' ||
                                 c >= '0' && c <= '9' || c == '-' || c == '_'))) throw Invalid();
            var bytes = Convert.FromBase64String(value.Replace('-','+').Replace('_','/') +
                new string('=', (4 - value.Length % 4) % 4));
            if (bytes[0] < 1 || bytes[0] > 140 || bytes.Length != FixedBytes + bytes[0] ||
                Token(bytes) != value) throw Invalid();
            int body = bytes.Length - HashSize;
            using (var hash = SHA256.Create())
                if (!hash.ComputeHash(bytes, 0, body).SequenceEqual(bytes.Skip(body))) throw Invalid();
            using (var r = new BinaryReader(new MemoryStream(bytes, 0, body)))
            {
                name = Utf8.GetString(r.ReadBytes(r.ReadByte()));
                ValidateName(name);
                int preamp = r.ReadInt32();
                if (preamp < -24000 || preamp > 0) throw Invalid();
                var json = new StringBuilder("{\"bypass\":0,\"preamp\":")
                    .Append((preamp / 1000m).ToString(CultureInfo.InvariantCulture)).Append(",\"bands\":[");
                bool enabled = false;
                for (int i = 1; i <= 20; i++)
                {
                    byte kind = r.ReadByte();
                    int f = r.ReadInt32(), g = r.ReadInt32(), q = r.ReadInt32();
                    if (kind > 6 || kind == 3 || f < 10000 || f > 20000000 ||
                        g < -24000 || g > 24000 || q < 1000 || q > 200000) throw Invalid();
                    enabled |= kind >= 4;
                    if (i > 1) json.Append(',');
                    json.AppendFormat(CultureInfo.InvariantCulture,
                        "{{\"i\":{0},\"on\":{1},\"type\":\"{2}\",\"freq\":{3},\"gain\":{4},\"q\":{5}}}",
                        i, kind >= 4 ? "true" : "false", Types[kind % 4], f / 1000m, g / 1000m, q / 10000m);
                }
                if (!enabled || r.BaseStream.Position != body) throw Invalid();
                peq = json.Append("]}").ToString();
            }
        }
    }
}
