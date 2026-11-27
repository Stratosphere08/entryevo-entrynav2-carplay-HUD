import lldb
import struct

debugger = lldb.debugger
target = debugger.GetTargetAtIndex(0)
process = target.GetProcess()
thread = process.GetSelectedThread()
sp = thread.GetFrameAtIndex(0).GetSP()
error = lldb.SBError()
data = process.ReadMemory(sp, 0x2000, error)
if error.Fail():
    print("stack read failed: %s" % error)
else:
    print("stack scan sp=0x%x bytes=%d" % (sp, len(data)))
    for offset in range(0, len(data) - 3, 4):
        value = struct.unpack_from("<I", data, offset)[0]
        address = target.ResolveLoadAddress(value)
        module = address.GetModule()
        if not module.IsValid():
            continue
        symbol = address.GetSymbol()
        name = symbol.GetName() if symbol.IsValid() else "<no symbol>"
        print("sp+0x%04x -> 0x%08x %s %s + 0x%x" % (
            offset, value, module.GetFileSpec().GetFilename(), name,
            address.GetOffset() - symbol.GetStartAddress().GetOffset()
            if symbol.IsValid() else 0))
    print("stack strings:")
    current = bytearray()
    start = 0
    for index, byte in enumerate(data + b"\0"):
        if 32 <= byte < 127:
            if not current:
                start = index
            current.append(byte)
        else:
            if len(current) >= 5:
                print("sp+0x%04x %s" % (start, current.decode("ascii", "replace")))
            current = bytearray()
