// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"context"
	"encoding/binary"
	"net"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

const stockChecksAvailable = true

var tcpTable = windows.NewLazySystemDLL("iphlpapi.dll").NewProc("GetExtendedTcpTable")

func stockConnectionOwned(ctx context.Context, conn net.Conn, pid uint32) bool {
	local, localOK := conn.LocalAddr().(*net.TCPAddr)
	remote, remoteOK := conn.RemoteAddr().(*net.TCPAddr)
	if !localOK || !remoteOK || !local.IP.Equal(net.IPv4(127, 0, 0, 1)) || !remote.IP.Equal(local.IP) {
		return false
	}
	for attempt := 0; attempt < 6; attempt++ {
		if stockTCPMatch(uint16(remote.Port), uint16(local.Port), pid) {
			return true
		}
		select {
		case <-ctx.Done():
			return false
		case <-time.After(8 * time.Millisecond):
		}
	}
	return false
}

func stockTCPMatch(server, client uint16, pid uint32) bool {
	call := func(table uintptr, size *uint32) uintptr {
		result, _, _ := tcpTable.Call(table, uintptr(unsafe.Pointer(size)), 0, windows.AF_INET, 5, 0)
		return result
	}
	var size uint32
	if call(0, &size) != uintptr(windows.ERROR_INSUFFICIENT_BUFFER) || size < 4 || size > 16<<20 {
		return false
	}
	buf := make([]byte, size)
	if call(uintptr(unsafe.Pointer(&buf[0])), &size) != 0 {
		return false
	}
	rows := binary.LittleEndian.Uint32(buf)
	for row := 0; uint32(row) < rows && 4+(row+1)*24 <= len(buf); row++ {
		b := buf[4+row*24:]
		if binary.LittleEndian.Uint32(b[0:]) == 5 &&
			binary.LittleEndian.Uint32(b[4:]) == 0x0100007f &&
			binary.BigEndian.Uint16(b[8:]) == server &&
			binary.LittleEndian.Uint32(b[12:]) == 0x0100007f &&
			binary.BigEndian.Uint16(b[16:]) == client &&
			binary.LittleEndian.Uint32(b[20:]) == pid {
			return true
		}
	}
	return false
}
