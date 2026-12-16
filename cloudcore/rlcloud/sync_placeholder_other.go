//go:build !windows

package main

import "os"

func isSyncPlaceholder(_ *os.File) bool { return false }
