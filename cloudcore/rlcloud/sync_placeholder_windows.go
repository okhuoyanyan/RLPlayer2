package main

import (
	"os"
	"unsafe"

	"golang.org/x/sys/windows"
)

func isSyncPlaceholder(file *os.File) bool {
	// Query attributes from the already-rooted open file, not a reconstructed path.
	var info struct{ Attributes, Tag uint32 }
	err := windows.GetFileInformationByHandleEx(windows.Handle(file.Fd()), windows.FileAttributeTagInfo,
		(*byte)(unsafe.Pointer(&info)), uint32(unsafe.Sizeof(info)))
	return err == nil && info.Attributes&windows.FILE_ATTRIBUTE_DIRECTORY == 0 &&
		info.Attributes&windows.FILE_ATTRIBUTE_REPARSE_POINT != 0 && info.Tag&0xffff0fff == 0x9000001a
}
