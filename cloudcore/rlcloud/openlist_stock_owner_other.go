//go:build !windows

package main

import (
	"context"
	"net"
)

const stockChecksAvailable = false

func stockConnectionOwned(context.Context, net.Conn, uint32) bool { return false }
