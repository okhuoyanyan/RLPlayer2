using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

namespace Rla.RlpImporter
{
    // 两端共用固定长度数据区。校验摘要用来发现传输损坏，不作为发布者签名。
    internal static class PresetResource
    {
        internal const int Size = 8192;
        private const int HashLength = 32;
        private const int BodyLength = Size - HashLength;
        private static readonly byte[] Header = Encoding.ASCII.GetBytes("RLA-EQ16-V1\n");
        private static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);

        internal static void CheckName(string name)
        {
            if (string.IsNullOrWhiteSpace(name) || name.Any(char.IsControl) ||
                name.Length > 64 || Utf8.GetByteCount(name) > 140)
                throw new InvalidDataException("请填写有效方案名，最多 64 个字符，中文约 46 字。");
        }

        internal static byte[] Encode(string name, string peqJson)
        {
            CheckName(name);
            if (string.IsNullOrWhiteSpace(peqJson) || peqJson.Length > BodyLength)
                throw Invalid();
            byte[] title = Utf8.GetBytes(name.Trim()), peq = Utf8.GetBytes(peqJson);
            if (Header.Length + 4 + title.Length + peq.Length > BodyLength) throw Invalid();
            var block = new byte[Size];
            using (var writer = new BinaryWriter(new MemoryStream(block)))
            {
                writer.Write(Header);
                writer.Write((ushort)title.Length);
                writer.Write((ushort)peq.Length);
                writer.Write(title);
                writer.Write(peq);
            }
            using (var hash = SHA256.Create()) hash.ComputeHash(block, 0, BodyLength).CopyTo(block, BodyLength);
            return block;
        }

        internal static void Decode(Stream resource, out string name, out string peqJson)
        {
            if (resource == null || resource.Length < Size || resource.Length > Size + 128) throw Invalid();
            using (var reader = new BinaryReader(resource, Utf8, true))
            {
                // MSBuild 产生的模板可能带 UTF-8 BOM。
                byte[] prefix = reader.ReadBytes(3);
                if (!prefix.SequenceEqual(new byte[] { 0xEF,0xBB,0xBF })) resource.Position = 0;
                byte[] block = reader.ReadBytes(Size);
                if (block.Length != Size || !block.Take(Header.Length).SequenceEqual(Header)) throw Invalid();
                using (var hash = SHA256.Create())
                    if (!hash.ComputeHash(block,0,BodyLength).SequenceEqual(block.Skip(BodyLength))) throw Invalid();
                using (var data = new BinaryReader(new MemoryStream(block)))
                {
                    data.BaseStream.Position = Header.Length;
                    int titleSize = data.ReadUInt16(), peqSize = data.ReadUInt16();
                    if (titleSize > 140 || peqSize == 0 || data.BaseStream.Position + titleSize + peqSize > BodyLength)
                        throw Invalid();
                    name = Utf8.GetString(data.ReadBytes(titleSize));
                    CheckName(name);
                    peqJson = Utf8.GetString(data.ReadBytes(peqSize));
                }
            }
        }

        private static InvalidDataException Invalid() =>
            new InvalidDataException("未读到完整的 RLA 调音方案。请重新复制或导出这份文件。");
    }
}
