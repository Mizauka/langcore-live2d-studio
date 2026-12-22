import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:path/path.dart' as p;

/// Pure-Dart zero-dependency PKZIP reader & writer (STORE + raw DEFLATE, UTF-8 GPBF bit 11).
/// Strictly rejects path traversal (`..`, leading `/`, Windows backslashes, drive prefixes).
class LangRigZipCodec {
  static final Uint32List _crcTable = _buildCrcTable();
  static final RegExp _safeRelRe = RegExp(r'^(?!\/)(?!.*\.\.(?:\/|$))[^\\]+$');

  static Uint32List _buildCrcTable() {
    final table = Uint32List(256);
    for (int i = 0; i < 256; i++) {
      int c = i;
      for (int k = 0; k < 8; k++) {
        c = (c & 1) != 0 ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
      }
      table[i] = c & 0xFFFFFFFF;
    }
    return table;
  }

  static int crc32(Uint8List data) {
    int crc = 0xFFFFFFFF;
    for (int i = 0; i < data.length; i++) {
      crc = _crcTable[(crc ^ data[i]) & 0xFF] ^ (crc >>> 8);
    }
    return (crc ^ 0xFFFFFFFF) & 0xFFFFFFFF;
  }

  static String? normalizeSafeRelPath(String raw) {
    var cleaned = raw.trim();
    if (cleaned.startsWith('./')) cleaned = cleaned.substring(2);
    if (cleaned.isEmpty || !_safeRelRe.hasMatch(cleaned)) return null;
    if (cleaned.length >= 2 && cleaned[1] == ':') return null;
    return cleaned;
  }

  static bool isZipBytes(Uint8List bytes) {
    return bytes.length >= 4 &&
        bytes[0] == 0x50 &&
        bytes[1] == 0x4B &&
        ((bytes[2] == 0x03 && bytes[3] == 0x04) ||
            (bytes[2] == 0x05 && bytes[3] == 0x06));
  }

  static Uint8List encode(Map<String, Uint8List> files, {Set<String>? storeOnlyExtensions}) {
    final storeExts = storeOnlyExtensions ?? const {'.psd', '.psb', '.png', '.jpg', '.jpeg', '.webp'};
    final keys = files.keys.toList()..sort();

    final localOut = BytesBuilder(copy: false);
    final cdOut = BytesBuilder(copy: false);
    final rawDeflate = ZLibEncoder(raw: true, level: 6);
    int offset = 0;

    for (final rawName in keys) {
      final safeName = normalizeSafeRelPath(rawName);
      if (safeName == null) {
        throw FormatException('Unsafe ZIP entry path: $rawName');
      }
      final nameBytes = Uint8List.fromList(utf8.encode(safeName));
      final rawBytes = files[rawName]!;
      final crc = crc32(rawBytes);
      final ext = p.extension(safeName).toLowerCase();
      final shouldCompress = !storeExts.contains(ext) && rawBytes.length > 64;

      int method = 0;
      Uint8List payload = rawBytes;
      if (shouldCompress) {
        final deflated = Uint8List.fromList(rawDeflate.convert(rawBytes));
        if (deflated.length < rawBytes.length) {
          method = 8;
          payload = deflated;
        }
      }

      const gpbf = 0x0800; // UTF-8 filename flag
      final lfh = ByteData(30);
      lfh.setUint32(0, 0x04034B50, Endian.little);
      lfh.setUint16(4, 20, Endian.little);
      lfh.setUint16(6, gpbf, Endian.little);
      lfh.setUint16(8, method, Endian.little);
      lfh.setUint16(10, 0, Endian.little);
      lfh.setUint16(12, 0x5421, Endian.little);
      lfh.setUint32(14, crc, Endian.little);
      lfh.setUint32(18, payload.length, Endian.little);
      lfh.setUint32(22, rawBytes.length, Endian.little);
      lfh.setUint16(26, nameBytes.length, Endian.little);
      lfh.setUint16(28, 0, Endian.little);

      localOut.add(lfh.buffer.asUint8List());
      localOut.add(nameBytes);
      localOut.add(payload);

      final cdh = ByteData(46);
      cdh.setUint32(0, 0x02014B50, Endian.little);
      cdh.setUint16(4, 20, Endian.little);
      cdh.setUint16(6, 20, Endian.little);
      cdh.setUint16(8, gpbf, Endian.little);
      cdh.setUint16(10, method, Endian.little);
      cdh.setUint16(12, 0, Endian.little);
      cdh.setUint16(14, 0x5421, Endian.little);
      cdh.setUint32(16, crc, Endian.little);
      cdh.setUint32(20, payload.length, Endian.little);
      cdh.setUint32(24, rawBytes.length, Endian.little);
      cdh.setUint16(28, nameBytes.length, Endian.little);
      cdh.setUint16(30, 0, Endian.little);
      cdh.setUint16(32, 0, Endian.little);
      cdh.setUint16(34, 0, Endian.little);
      cdh.setUint16(36, 0, Endian.little);
      cdh.setUint32(38, 0, Endian.little);
      cdh.setUint32(42, offset, Endian.little);

      cdOut.add(cdh.buffer.asUint8List());
      cdOut.add(nameBytes);
      offset += 30 + nameBytes.length + payload.length;
    }

    final cdBytes = cdOut.takeBytes();
    final eocd = ByteData(22);
    eocd.setUint32(0, 0x06054B50, Endian.little);
    eocd.setUint16(4, 0, Endian.little);
    eocd.setUint16(6, 0, Endian.little);
    eocd.setUint16(8, keys.length, Endian.little);
    eocd.setUint16(10, keys.length, Endian.little);
    eocd.setUint32(12, cdBytes.length, Endian.little);
    eocd.setUint32(16, offset, Endian.little);
    eocd.setUint16(20, 0, Endian.little);

    final full = BytesBuilder(copy: false);
    full.add(localOut.takeBytes());
    full.add(cdBytes);
    full.add(eocd.buffer.asUint8List());
    return full.takeBytes();
  }

  static Map<String, Uint8List> decode(Uint8List bytes) {
    if (bytes.length < 22) {
      throw const FormatException('ZIP buffer too small');
    }
    final bd = ByteData.sublistView(bytes);
    final minOff = bytes.length > 65557 ? bytes.length - 65557 : 0;
    int eocdOff = -1;
    for (int i = bytes.length - 22; i >= minOff; i--) {
      if (bd.getUint32(i, Endian.little) == 0x06054B50) {
        final commentLen = bd.getUint16(i + 20, Endian.little);
        if (i + 22 + commentLen == bytes.length) {
          eocdOff = i;
          break;
        }
      }
    }
    if (eocdOff < 0) {
      throw const FormatException('ZIP EOCD signature not found');
    }

    final count = bd.getUint16(eocdOff + 10, Endian.little);
    final cdSize = bd.getUint32(eocdOff + 12, Endian.little);
    final cdOff = bd.getUint32(eocdOff + 16, Endian.little);
    final rawInflate = ZLibDecoder(raw: true);
    final out = <String, Uint8List>{};

    int pos = cdOff;
    for (int i = 0; i < count && pos + 46 <= cdOff + cdSize; i++) {
      if (bd.getUint32(pos, Endian.little) != 0x02014B50) {
        throw const FormatException('Corrupt ZIP central directory');
      }
      final method = bd.getUint16(pos + 10, Endian.little);
      final expectedCrc = bd.getUint32(pos + 16, Endian.little);
      final compSz = bd.getUint32(pos + 20, Endian.little);
      final uncompSz = bd.getUint32(pos + 24, Endian.little);
      final nameLen = bd.getUint16(pos + 28, Endian.little);
      final extraLen = bd.getUint16(pos + 30, Endian.little);
      final commentLen = bd.getUint16(pos + 32, Endian.little);
      final localOff = bd.getUint32(pos + 42, Endian.little);

      final rawName = utf8.decode(bytes.sublist(pos + 46, pos + 46 + nameLen));
      pos += 46 + nameLen + extraLen + commentLen;

      if (rawName.endsWith('/')) continue;
      final safeName = normalizeSafeRelPath(rawName);
      if (safeName == null) continue;

      if (bd.getUint32(localOff, Endian.little) != 0x04034B50) {
        throw const FormatException('Corrupt ZIP local header');
      }
      final lfNameLen = bd.getUint16(localOff + 26, Endian.little);
      final lfExtraLen = bd.getUint16(localOff + 28, Endian.little);
      final dataOff = localOff + 30 + lfNameLen + lfExtraLen;
      final slice = bytes.sublist(dataOff, dataOff + compSz);

      final Uint8List data;
      if (method == 0) {
        data = Uint8List.fromList(slice);
      } else if (method == 8) {
        data = Uint8List.fromList(rawInflate.convert(slice));
      } else {
        throw FormatException('Unsupported ZIP compression method: $method');
      }
      if (data.length != uncompSz) {
        throw FormatException('ZIP uncompressed size mismatch for $safeName');
      }
      if (expectedCrc != 0 && crc32(data) != expectedCrc) {
        throw FormatException('ZIP CRC32 mismatch for $safeName');
      }
      out[safeName] = data;
    }
    return out;
  }
}
