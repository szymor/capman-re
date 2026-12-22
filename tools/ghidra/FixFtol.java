// Give MSVC's __ftol its real signature: it takes its argument in x87 ST0 and returns a
// 64-bit integer in EDX:EAX. Without this the decompiler drops the converted expression.
// @category Capman

import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.LongLongDataType;
import ghidra.program.model.data.Float10DataType;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.SourceType;

public class FixFtol extends GhidraScript {
    @Override
    protected void run() throws Exception {
        Function f = getFunctionAt(toAddr(0x419970));
        if (f == null || !f.getName().equals("__ftol")) { printerr("__ftol not found"); return; }
        VariableStorage in = new VariableStorage(currentProgram, currentProgram.getRegister("ST0"));
        VariableStorage out = new VariableStorage(currentProgram,
            currentProgram.getRegister("EDX"), currentProgram.getRegister("EAX"));
        ReturnParameterImpl ret = new ReturnParameterImpl(LongLongDataType.dataType, out, currentProgram);
        ParameterImpl p = new ParameterImpl("x", Float10DataType.dataType, in, currentProgram);
        f.updateFunction("__cdecl", ret, java.util.List.of(p),
            Function.FunctionUpdateType.CUSTOM_STORAGE, true, SourceType.USER_DEFINED);
        println("__ftol signature: " + f.getSignature());
    }
}
