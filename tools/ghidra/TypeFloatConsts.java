// Define float/double data at every constant address that an x87 instruction loads from a
// non-writable block, so the decompiler prints literal values instead of _DAT_xxx.
// @category Capman

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.DoubleDataType;
import ghidra.program.model.data.FloatDataType;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;

public class TypeFloatConsts extends GhidraScript {
    @Override
    protected void run() throws Exception {
        Listing listing = currentProgram.getListing();
        int n = 0;
        for (Instruction ins : listing.getInstructions(true)) {
            String m = ins.getMnemonicString().toLowerCase();
            if (!m.startsWith("f") || m.startsWith("fi") || m.startsWith("fst") || m.startsWith("fnst")
                    || m.startsWith("fldcw") || m.startsWith("fldenv")) continue;
            for (int op = 0; op < ins.getNumOperands(); op++) {
                String rep = ins.getDefaultOperandRepresentation(op).toLowerCase();
                int size = (rep.startsWith("dword") || rep.startsWith("float")) ? 4 : (rep.startsWith("qword") || rep.startsWith("double")) ? 8 : 0;
                if (size == 0) continue;
                for (ghidra.program.model.symbol.Reference r : ins.getOperandReferences(op)) {
                    Address a = r.getToAddress();
                    MemoryBlock b = currentProgram.getMemory().getBlock(a);
                    if (b == null || b.isWrite() || b.isExecute()) continue;
                    Data d = listing.getDataAt(a);
                    if (d != null && d.isDefined() && d.getLength() == size
                            && (d.getDataType() instanceof FloatDataType || d.getDataType() instanceof DoubleDataType)) continue;
                    try {
                        listing.clearCodeUnits(a, a.add(size - 1), false);
                        listing.createData(a, size == 4 ? FloatDataType.dataType : DoubleDataType.dataType);
                        n++;
                    } catch (Exception e) { printerr(a + ": " + e.getMessage()); }
                }
            }
        }
        println("typed " + n + " float constants");
    }
}
