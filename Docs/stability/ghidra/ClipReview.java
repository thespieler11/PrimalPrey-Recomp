// Cross-check the known December edge helper without a native decompiler.
// Run with analyzeHeadless -readOnly -noanalysis on the pinned PE only.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.pcode.PcodeOp;
import java.util.Set;

public class ClipReview extends GhidraScript {
    private static final String BUILD =
        "4fe6aeb880f424ba67b0a06dfe65e13bc359b21d5f4b3f549cfb9642bb1b6278";
    private static final Set<Integer> DETAIL = Set.of(
        0x528d21, 0x528db3, 0x528dc2, 0x528dca, 0x528ddc, 0x528ddf);

    private void reviewBlock(String label, int pc, int end) throws Exception {
        disassemble(toAddr(pc));
        int count = 0;
        while (pc < end) {
            Instruction insn = getInstructionAt(toAddr(pc));
            if (insn == null) throw new IllegalStateException("Missing boundary " + toAddr(pc));
            println(label + " " + insn.getAddress() + " " + insn);
            pc += insn.getLength();
            count++;
        }
        if (pc != end) throw new IllegalStateException("Review extent for " + label);
        println("Complete " + label + " with " + count + " instructions");
    }

    @Override
    public void run() throws Exception {
        if (!BUILD.equalsIgnoreCase(currentProgram.getExecutableSHA256()) ||
                currentProgram.getImageBase().getOffset() != 0x400000) {
            throw new IllegalArgumentException("Expected the December PE at its preferred base");
        }
        println("Verified");
        int pc = 0x528cb0, count = 0;
        disassemble(toAddr(pc));
        while (pc < 0x528e63) {
            Instruction insn = getInstructionAt(toAddr(pc));
            if (insn == null) throw new IllegalStateException("Missing boundary " + toAddr(pc));
            println("Edge " + insn.getAddress() + " " + insn);
            if (DETAIL.contains(pc)) {
                for (PcodeOp op : insn.getPcode()) println("  " + op);
            }
            pc += insn.getLength();
            count++;
        }
        if (pc != 0x528e63 || count != 145) throw new IllegalStateException("Review helper extent");
        println("Complete helper with " + count + " instructions");
        reviewBlock("Constructor", 0x513ca0, 0x513ce3);
        reviewBlock("Queue", 0x502dcc, 0x503073);
        reviewBlock("Keys", 0x52485c, 0x5248cb);
        reviewBlock("Packet", 0x525f60, 0x52602a);
        reviewBlock("Receiver", 0x4dc347, 0x4dc41e);
        reviewBlock("Root", 0x512e30, 0x5131e8);
        reviewBlock("Fill", 0x529457, 0x529595);
        reviewBlock("Scan", 0x50aa89, 0x50ac17);
        println("Not verified");
        println("Runtime inputs, taken branches and execution history");
        println("Assumptions");
        println("Published entry point and x86 PE mapping. Static decoding only.");
    }
}
