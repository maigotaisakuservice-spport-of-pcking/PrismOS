#!/usr/bin/env python3
"""サンプル pcap の生成。

パケット解析ビューアーの試用用に、決定的な
sample.pcap を組み立てて C のバイト列として
書き出す:

  shell/sample_pcap.h  組み込みファイル sample.pcap

中身: ARP 要求 / 応答、DNS 問い合わせ / 応答
(圧縮ポインタつき)、TCP 3 ウェイハンドシェイク、
HTTP GET / 200 応答、TLS ClientHello (SNI つき)、
ICMP echo 要求 / 応答、DHCP Discover、IPv6 の
UDP/DNS、VLAN タグつき UDP。チェックサムは
すべて正しく計算する。生成物はリポジトリに置き、
ビルドでは再生成しない。
"""
import os
import struct

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                    "..")

CLIENT_MAC = bytes.fromhex("525400123456")
SERVER_MAC = bytes.fromhex("525400abcdef")
CLIENT_IP = bytes([192, 168, 1, 10])
SERVER_IP = bytes([192, 168, 1, 1])
DNS_IP = bytes([192, 168, 1, 53])


def cksum(data):
    if len(data) % 2:
        data += b"\x00"
    total = sum(struct.unpack(">%dH" % (len(data) // 2), data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return (~total) & 0xFFFF


def eth(dst, src, ethertype, payload, vlan=None):
    frame = dst + src
    if vlan is not None:
        frame += struct.pack(">HH", 0x8100, vlan)
    frame += struct.pack(">H", ethertype) + payload
    return frame


def ipv4(src, dst, proto, payload, ident=1, ttl=64):
    total = 20 + len(payload)
    hdr = struct.pack(">BBHHHBBH", 0x45, 0, total, ident,
                      0x4000, ttl, proto, 0) + src + dst
    hdr = hdr[:10] + struct.pack(">H", cksum(hdr)) + hdr[12:]
    return hdr + payload


def ipv6(src, dst, nxt, payload, hop=64):
    hdr = struct.pack(">IHBB", 0x60000000, len(payload), nxt,
                      hop) + src + dst
    return hdr + payload


def tcp(src_ip, dst_ip, sport, dport, seq, ack, flags,
        payload=b"", win=64240):
    off_flags = (5 << 12) | flags
    hdr = struct.pack(">HHIIHHHH", sport, dport, seq, ack,
                      off_flags, win, 0, 0)
    pseudo = src_ip + dst_ip + struct.pack(
        ">BBH", 0, 6, len(hdr) + len(payload))
    chk = cksum(pseudo + hdr + payload)
    hdr = hdr[:16] + struct.pack(">H", chk) + hdr[18:]
    return hdr + payload


def udp(src_ip, dst_ip, sport, dport, payload, v6=False):
    length = 8 + len(payload)
    hdr = struct.pack(">HHHH", sport, dport, length, 0)
    if v6:
        pseudo = src_ip + dst_ip + struct.pack(
            ">I3xB", length, 17)
    else:
        pseudo = src_ip + dst_ip + struct.pack(
            ">BBH", 0, 17, length)
    chk = cksum(pseudo + hdr + payload)
    if chk == 0:
        chk = 0xFFFF
    hdr = hdr[:6] + struct.pack(">H", chk)
    return hdr + payload


def icmp(src_ip, dst_ip, typ, code, rest, payload=b""):
    msg = struct.pack(">BBH", typ, code, 0) + rest + payload
    msg = msg[:2] + struct.pack(">H", cksum(msg)) + msg[4:]
    return msg


def arp(op, sha, spa, tha, tpa):
    return struct.pack(">HHBBH", 1, 0x0800, 6, 4, op) + \
        sha + spa + tha + tpa


def dns_name(name):
    out = b""
    for part in name.split("."):
        out += bytes([len(part)]) + part.encode()
    return out + b"\x00"


def dns_query():
    return struct.pack(">HHHHHH", 0x1234, 0x0100, 1, 0, 0, 0) \
        + dns_name("example.com") + struct.pack(">HH", 1, 1)


def dns_response():
    hdr = struct.pack(">HHHHHH", 0x1234, 0x8180, 1, 1, 0, 0)
    question = dns_name("example.com") + \
        struct.pack(">HH", 1, 1)
    answer = b"\xc0\x0c" + struct.pack(
        ">HHIH", 1, 1, 300, 4) + bytes([93, 184, 216, 34])
    return hdr + question + answer


def tls_client_hello(sni):
    name = sni.encode()
    server_name = struct.pack(">H", len(name) + 3) + \
        b"\x00" + struct.pack(">H", len(name)) + name
    ext = struct.pack(">HH", 0, len(server_name)) + server_name
    body = b"\x03\x03" + bytes(range(32)) + b"\x00" + \
        struct.pack(">H", 2) + b"\x13\x01" + b"\x01\x00" + \
        struct.pack(">H", len(ext)) + ext
    handshake = b"\x01" + len(body).to_bytes(3, "big") + body
    return b"\x16\x03\x01" + struct.pack(
        ">H", len(handshake)) + handshake


def dhcp_discover():
    msg = bytearray(240)
    msg[0] = 1
    msg[1] = 1
    msg[2] = 6
    msg[4:8] = struct.pack(">I", 0x3903F326)
    msg[28:34] = CLIENT_MAC
    msg[236:240] = bytes([99, 130, 83, 99])
    options = bytes([53, 1, 1, 55, 3, 1, 3, 6, 255])
    return bytes(msg) + options


def build_packets():
    pkts = []
    broadcast = b"\xff" * 6
    # 1-2: ARP
    pkts.append(eth(broadcast, CLIENT_MAC, 0x0806,
                    arp(1, CLIENT_MAC, CLIENT_IP,
                        b"\x00" * 6, SERVER_IP)))
    pkts.append(eth(CLIENT_MAC, SERVER_MAC, 0x0806,
                    arp(2, SERVER_MAC, SERVER_IP,
                        CLIENT_MAC, CLIENT_IP)))
    # 3-4: DNS
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, DNS_IP, 17,
                         udp(CLIENT_IP, DNS_IP, 53123, 53,
                             dns_query()), ident=2)))
    pkts.append(eth(CLIENT_MAC, SERVER_MAC, 0x0800,
                    ipv4(DNS_IP, CLIENT_IP, 17,
                         udp(DNS_IP, CLIENT_IP, 53, 53123,
                             dns_response()), ident=3)))
    # 5-7: TCP handshake to port 80
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 6,
                         tcp(CLIENT_IP, SERVER_IP, 49152, 80,
                             1000, 0, 0x02), ident=4)))
    pkts.append(eth(CLIENT_MAC, SERVER_MAC, 0x0800,
                    ipv4(SERVER_IP, CLIENT_IP, 6,
                         tcp(SERVER_IP, CLIENT_IP, 80, 49152,
                             5000, 1001, 0x12), ident=5)))
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 6,
                         tcp(CLIENT_IP, SERVER_IP, 49152, 80,
                             1001, 5001, 0x10), ident=6)))
    # 8-9: HTTP
    get = (b"GET /index.html HTTP/1.1\r\n"
           b"Host: example.com\r\n"
           b"User-Agent: PrismBrowser\r\n\r\n")
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 6,
                         tcp(CLIENT_IP, SERVER_IP, 49152, 80,
                             1001, 5001, 0x18, get),
                         ident=7)))
    resp = (b"HTTP/1.1 200 OK\r\n"
            b"Content-Type: text/html\r\n"
            b"Content-Length: 13\r\n\r\n"
            b"Hello, Prism!")
    pkts.append(eth(CLIENT_MAC, SERVER_MAC, 0x0800,
                    ipv4(SERVER_IP, CLIENT_IP, 6,
                         tcp(SERVER_IP, CLIENT_IP, 80, 49152,
                             5001, 1001 + len(get), 0x18,
                             resp), ident=8)))
    # 10: TLS ClientHello
    hello = tls_client_hello("example.com")
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 6,
                         tcp(CLIENT_IP, SERVER_IP, 49153, 443,
                             2000, 9000, 0x18, hello),
                         ident=9)))
    # 11-12: ICMP echo
    echo = struct.pack(">HH", 0x4242, 1) + b"prism-ping"
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 1,
                         icmp(CLIENT_IP, SERVER_IP, 8, 0,
                              echo[:4], echo[4:]),
                         ident=10)))
    pkts.append(eth(CLIENT_MAC, SERVER_MAC, 0x0800,
                    ipv4(SERVER_IP, CLIENT_IP, 1,
                         icmp(SERVER_IP, CLIENT_IP, 0, 0,
                              echo[:4], echo[4:]),
                         ident=11)))
    # 13: DHCP Discover
    zero = bytes([0, 0, 0, 0])
    bcast = bytes([255, 255, 255, 255])
    pkts.append(eth(broadcast, CLIENT_MAC, 0x0800,
                    ipv4(zero, bcast, 17,
                         udp(zero, bcast, 68, 67,
                             dhcp_discover()), ident=12)))
    # 14: IPv6 DNS query
    src6 = bytes.fromhex("fe80000000000000025400fffe123456")
    dst6 = bytes.fromhex("20014860486000000000000000008888")
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x86DD,
                    ipv6(src6, dst6, 17,
                         udp(src6, dst6, 53124, 53,
                             dns_query(), v6=True))))
    # 15: VLAN tagged UDP
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 17,
                         udp(CLIENT_IP, SERVER_IP, 12345,
                             9999, b"vlan-test"), ident=13),
                    vlan=100))
    # 16: TCP FIN
    pkts.append(eth(SERVER_MAC, CLIENT_MAC, 0x0800,
                    ipv4(CLIENT_IP, SERVER_IP, 6,
                         tcp(CLIENT_IP, SERVER_IP, 49152, 80,
                             1001 + len(get),
                             5001 + len(resp), 0x11),
                         ident=14)))
    return pkts


def build_pcap():
    out = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0,
                      262144, 1)
    base_sec = 1767225600  # 2026-01-01 00:00:00 UTC
    for i, frame in enumerate(build_packets()):
        out += struct.pack("<IIII", base_sec + i,
                           100000 + i * 50000,
                           len(frame), len(frame))
        out += frame
    return out


def write_header(path, name, data):
    lines = []
    lines.append("/* scripts/make-sample-pcap.py で生成。"
                 "手で編集しない。 */")
    lines.append("static const unsigned char %s[] = {" % name)
    for i in range(0, len(data), 12):
        chunk = data[i:i + 12]
        lines.append("    " + " ".join(
            "0x%02x," % b for b in chunk))
    lines.append("};")
    lines.append("static const unsigned int %s_len = %d;"
                 % (name, len(data)))
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    data = build_pcap()
    path = os.path.join(ROOT, "shell", "sample_pcap.h")
    write_header(path, "prism_sample_pcap", data)
    print("wrote %s (%d bytes, %d packets)"
          % (path, len(data), len(build_packets())))


if __name__ == "__main__":
    main()
