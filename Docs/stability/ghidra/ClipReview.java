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
        0x528d14, 0x528d21, 0x528d3c, 0x528d44, 0x528db3, 0x528dc2, 0x528dca,
        0x528ddc, 0x528ddf, 0x5290ed, 0x5290f4, 0x529105, 0x529107,
        0x5297b5, 0x529824, 0x529c40, 0x529c58, 0x529c8f, 0x529c90,
        0x5b8349, 0x5b834e, 0x5ba33b, 0x5ba422, 0x5ba428,
        0x5125dc, 0x5125f6, 0x512678, 0x51269d, 0x5126ab,
        0x5b9f1c, 0x5b9f26, 0x5b9f3a, 0x5b9f62, 0x5b9f8a, 0x5b9fb2,
        0x5b9fbc, 0x5ba034, 0x5ba048, 0x5ba05c, 0x5ba0ac, 0x5ba0b6,
        0x5bdb1a, 0x5bdb8a, 0x5ba904, 0x5ba90f, 0x5ba941, 0x5ba94f,
        0x5115f5, 0x511613, 0x51165b, 0x51166c, 0x51167a, 0x511691, 0x5116b4,
        0x5116e8, 0x511704, 0x5bb65d, 0x5bb47a, 0x5bd1ad, 0x5bd1de, 0x5bd296,
        0x5bbecc, 0x5bbef2, 0x5bbef8, 0x5bbf13, 0x5bc0d3, 0x5bc1ee,
        0x5125d8, 0x5125da, 0x5125df, 0x512c62, 0x512cb6, 0x512ccd,
        0x5115e3, 0x511723, 0x51177f, 0x511782, 0x5117cf, 0x5117e9,
        0x511803, 0x5118ca, 0x5118fc, 0x511903, 0x511908, 0x511a74,
        0x51290e, 0x51293b, 0x51295d, 0x51296c, 0x512970,
        0x5bb876, 0x5bb879, 0x5bb87c, 0x5bcb99, 0x5bcb9c, 0x5bcb9f,
        0x512596, 0x5126c4, 0x512842, 0x51286f, 0x512871, 0x512879, 0x5128ab, 0x5128b5,
        0x51a8b4, 0x51a8c9, 0x51a8d8, 0x51a8df, 0x51a8e8, 0x51aa46, 0x51aa5b,
        0x51aa6a, 0x51aa71, 0x51aa7a, 0x51dd81, 0x51dd85, 0x51dda0, 0x51dda8,
        0x51ddaf, 0x51ddc1, 0x5016c0, 0x5016ce, 0x50174a, 0x501752, 0x501758,
        0x5017a8, 0x5017d4, 0x5017de, 0x501832, 0x501838, 0x502ebb, 0x502ecb,
        0x512c2a, 0x512c30, 0x51271e, 0x512724, 0x51273e,
        0x512509, 0x512514, 0x512787, 0x512817, 0x512855,
        0x51d8d4, 0x51d996, 0x51d9eb, 0x51dd1e,
        0x510828, 0x510832, 0x510866, 0x5108da, 0x510911, 0x5109cc, 0x5109f0,
        0x511d1a, 0x511e3d, 0x511f97, 0x512104, 0x513054, 0x51307b, 0x51317e,
        0x5121b0, 0x5121c6, 0x5121d0, 0x5121d4, 0x512206, 0x51224e, 0x5122a3,
        0x51233f, 0x512343, 0x51236a, 0x51236e, 0x512382, 0x5123c9, 0x5123fc,
        0x512498, 0x51249c, 0x5124c3, 0x5124c7, 0x5bb87f, 0x5128d0, 0x512901,
        0x512304, 0x512310, 0x512455, 0x512468, 0x5bb86f, 0x5bb882,
        0x5b822f, 0x5b8236, 0x5b8240, 0x5bd838, 0x5bd92d,
        0x5127f8, 0x512800, 0x51280f, 0x529a44, 0x529a47, 0x529a49,
        0x528d95, 0x528d98, 0x528e41, 0x528e44, 0x528e46, 0x528f25, 0x528f8b,
        0x52902a, 0x529037, 0x5291c8, 0x5291cf, 0x529201, 0x5294b6, 0x529561,
        0x528dbc, 0x528dd6, 0x528ded, 0x528df2, 0x528e0d, 0x528e28, 0x528e35,
        0x5290f7, 0x52910c, 0x529118, 0x529143, 0x529150, 0x52916e,
        0x50a7e8, 0x50a7eb, 0x50a7ee, 0x50a848, 0x50a860, 0x50a872,
        0x50a8ac, 0x50a8c1, 0x50a8da, 0x50a8ec, 0x50a8f3, 0x50a8ff,
        0x50a901, 0x50a930, 0x50a986, 0x50a996, 0x50a9d3, 0x50a9d9,
        0x50a9dd, 0x50a9e5, 0x50a9e8, 0x50a9ec, 0x50ab9a,
        0x50a7be, 0x50a7dc, 0x50a7fd, 0x50a803, 0x50a84f, 0x50a858,
        0x50a85c, 0x50a8a2, 0x50a8a8, 0x50a9f8, 0x50a9ff, 0x50aa73,
        0x50aa7f, 0x50aa83, 0x50aaa5, 0x50aaa9, 0x50ab53, 0x50ab60,
        0x4f765c, 0x4f766b, 0x4f767c, 0x4f7753, 0x4f784e, 0x4f7871,
        0x50aae0, 0x50aaf3, 0x50aafc, 0x50aafd, 0x50ab08, 0x50ab12, 0x50ab15,
        0x4822ef, 0x482322, 0x482330, 0x4823c9, 0x482421, 0x410be1, 0x41c6e9,
        0x4dc34d, 0x4dc6bc, 0x4dc6bf, 0x4dbbe6, 0x4dd8c0, 0x50a2f1,
        0x48240b, 0x48241c, 0x4829d5, 0x4ddb60, 0x4ddb66, 0x4ddb6c,
        0x4812c4, 0x481310, 0x4709bf, 0x408dc1, 0x4dbb5c, 0x4dbb65, 0x4dbbb6,
        0x41c6da, 0x41cc31, 0x4dd8d3, 0x47ae48, 0x4dc46e, 0x4f367a, 0x4dcdd8,
        0x4dc31f, 0x4dc6d6, 0x4dc790, 0x4dc554, 0x4dd4b7, 0x4dd4c5, 0x4dd57f,
        0x4dd809, 0x4dd80f, 0x528b96, 0x528ac0, 0x4fe44c, 0x50306d,
        0x512aa1, 0x512ab2, 0x512ae2, 0x529f18, 0x529f3e, 0x529a15,
        0x528b15, 0x529949, 0x529955, 0x529a53, 0x529a59, 0x529f7f, 0x529f8c,
        0x529219, 0x529235, 0x5292cc, 0x5292d2, 0x5292d6, 0x5294da, 0x529505,
        0x52950e, 0x529524, 0x529555, 0x529558, 0x52955e, 0x529572, 0x529584,
        0x528d54, 0x528d92, 0x528ea3, 0x528ec0, 0x528ee8, 0x528f0f, 0x528f2a,
        0x528f4e, 0x528f75, 0x528f90, 0x528fb4, 0x528fbd, 0x528fc3, 0x528fca,
        0x529476, 0x52948e, 0x5294b0, 0x52956f, 0x529587,
        0x528fc8, 0x529473, 0x52948b, 0x5299a6, 0x5299b5, 0x529faf, 0x529fbc);

    private int reviewBlock(String label, int pc, int end) throws Exception {
        disassemble(toAddr(pc));
        int count = 0;
        while (pc < end) {
            Instruction insn = getInstructionAt(toAddr(pc));
            if (insn == null) throw new IllegalStateException("Missing boundary " + toAddr(pc));
            println(label + " " + insn.getAddress() + " " + insn);
            if (DETAIL.contains(pc)) {
                for (PcodeOp op : insn.getPcode()) println("  " + op);
            }
            pc += insn.getLength();
            count++;
        }
        if (pc != end) throw new IllegalStateException("Review extent for " + label);
        println("Complete " + label + " with " + count + " instructions");
        return count;
    }

    @Override
    public void run() throws Exception {
        if (!BUILD.equalsIgnoreCase(currentProgram.getExecutableSHA256()) ||
                currentProgram.getImageBase().getOffset() != 0x400000) {
            throw new IllegalArgumentException("Expected the December PE at its preferred base");
        }
        println("Verified");
        if (reviewBlock("Edge", 0x528cb0, 0x528e63) != 145) {
            throw new IllegalStateException("Review helper extent");
        }
        reviewBlock("Polygon", 0x528e70, 0x528fd5);
        reviewBlock("Vertical", 0x528fe0, 0x529112);
        reviewBlock("VerticalFinish", 0x529112, 0x529198);
        reviewBlock("ScanEdge", 0x5291a0, 0x529309);
        reviewBlock("Gather", 0x529933, 0x529a79);
        // Separate entries so padding after RET is never decoded as code.
        reviewBlock("Points", 0x529f10, 0x529f27);
        reviewBlock("Faces", 0x529f30, 0x529f47);
        reviewBlock("Width", 0x529f70, 0x529f95);
        reviewBlock("Height", 0x529fa0, 0x529fc5);
        reviewBlock("Constructor", 0x513ca0, 0x513ce3);
        reviewBlock("Queue", 0x502dcc, 0x503073);
        reviewBlock("Keys", 0x52485c, 0x5248f0);
        reviewBlock("Packet", 0x525f60, 0x52602a);
        reviewBlock("Receiver", 0x4dc347, 0x4dc41e);
        reviewBlock("Quality", 0x4dc41e, 0x4dc55a);
        reviewBlock("BaseCtor", 0x528a80, 0x528ab5);
        reviewBlock("DoubleCtor", 0x528ad0, 0x528b42);
        reviewBlock("QuadCtor", 0x528bc0, 0x528c32);
        reviewBlock("BaseGather", 0x5297a4, 0x52982e);
        reviewBlock("BaseSave", 0x529310, 0x52932c);
        reviewBlock("QuadGather", 0x529b53, 0x529c9a);
        reviewBlock("QuadSave", 0x529595, 0x5295b1);
        reviewBlock("FirstUse", 0x47094f, 0x470994);
        reviewBlock("InitCall", 0x46f9b7, 0x46fa54);
        reviewBlock("MathSetup", 0x470c0b, 0x470c49);
        reviewBlock("Precision", 0x5b833d, 0x5b8358);
        reviewBlock("Sine", 0x5ba320, 0x5ba434);
        reviewBlock("Project", 0x512570, 0x5126e8);
        reviewBlock("Box", 0x512c9d, 0x512e07);
        reviewBlock("View", 0x5115e0, 0x511a7f);
        reviewBlock("Ramp", 0x5128d0, 0x512a09);
        reviewBlock("MathSSE", 0x5b9f0d, 0x5ba106);
        reviewBlock("ViewPoint", 0x5bb840, 0x5bb88d);
        reviewBlock("OffsetX", 0x5bb650, 0x5bb66e);
        reviewBlock("OriginX", 0x5bb470, 0x5bb48b);
        reviewBlock("RotateMask", 0x5bd190, 0x5bd25d);
        reviewBlock("RotateX", 0x5bd290, 0x5bd29e);
        reviewBlock("AxisIdentity", 0x5bbea0, 0x5bbed6);
        reviewBlock("AxisX", 0x5bbee0, 0x5bbf1c);
        reviewBlock("Translate", 0x5bc0a0, 0x5bc0e4);
        reviewBlock("Scale", 0x5bc1b0, 0x5bc1fa);
        reviewBlock("AxisMin", 0x5bdb10, 0x5bdb23);
        reviewBlock("AxisMax", 0x5bdb80, 0x5bdb93);
        reviewBlock("AxisTrig", 0x5ba890, 0x5ba918);
        reviewBlock("AxisTrigAlt", 0x5ba920, 0x5ba958);
        reviewBlock("Matrix", 0x5bcad0, 0x5bcba6);
        reviewBlock("ReceiverAppend", 0x510820, 0x5109fc);
        reviewBlock("ReceiverCollect", 0x511a80, 0x512168);
        reviewBlock("ReceiverPoints", 0x5121b0, 0x5124db);
        reviewBlock("SSEControl", 0x5b822c, 0x5b8249);
        reviewBlock("ZeroRows", 0x5bd800, 0x5bd842);
        reviewBlock("ZeroTail", 0x5bd850, 0x5bd85f);
        reviewBlock("FillRows", 0x5bd8f0, 0x5bd939);
        reviewBlock("FillTail", 0x5bd940, 0x5bd951);
        reviewBlock("Root", 0x512e30, 0x5131e8);
        reviewBlock("Fill", 0x529457, 0x529595);
        reviewBlock("Resolve", 0x50a660, 0x50aa89);
        reviewBlock("Scan", 0x50aa89, 0x50ac17);
        reviewBlock("Load", 0x4f2bf3, 0x4f2cda);
        reviewBlock("Archive", 0x51b760, 0x51b88c);
        reviewBlock("Header", 0x51a402, 0x51a747);
        reviewBlock("FrameData", 0x51a7fd, 0x51ab92);
        reviewBlock("FrameSelect", 0x501660, 0x50186e);
        reviewBlock("ShellVisibility", 0x51dd3c, 0x51ddf0);
        reviewBlock("Group", 0x51b0dc, 0x51b152);
        reviewBlock("Remap", 0x51df00, 0x51e12e);
        reviewBlock("VertexCount", 0x51e4b2, 0x51e4dc);
        reviewBlock("PreShell", 0x51d160, 0x51d528);
        reviewBlock("Batch", 0x51d8c0, 0x51da10);
        reviewBlock("Insert", 0x51dd0f, 0x51dd3c);
        reviewBlock("Capacity", 0x5124e0, 0x512569);
        reviewBlock("Descend", 0x512857, 0x5128c8);
        reviewBlock("FinalCounts", 0x51ddf0, 0x51de3c);
        reviewBlock("GroupIndex", 0x51ce88, 0x51d155);
        reviewBlock("Prepass", 0x512bb0, 0x512c9d);
        reviewBlock("EmitFaces", 0x5126e8, 0x512857);
        reviewBlock("SurfaceInit", 0x4f7650, 0x4f788c);
        reviewBlock("DisplayGate", 0x482182, 0x4821fd);
        reviewBlock("OtherDisplay", 0x482282, 0x482370);
        reviewBlock("DisplayObject", 0x487020, 0x487038);
        reviewBlock("GetDisplay", 0x410bd0, 0x410be8);
        reviewBlock("ParserDelete", 0x513a80, 0x513a9e);
        reviewBlock("HuntEnable", 0x46e4af, 0x46e4c0);
        reviewBlock("ModeReady", 0x4dc6b0, 0x4dc6ce);
        reviewBlock("HuntPass", 0x50a280, 0x50a2f6);
        reviewBlock("Cooperative", 0x482370, 0x482461);
        reviewBlock("Restore", 0x482927, 0x4829f3);
        reviewBlock("ParserRestore", 0x4ddb60, 0x4ddb70);
        reviewBlock("ModeRelease", 0x48105b, 0x481063);
        reviewBlock("DisplayCleanup", 0x480cca, 0x480cf3);
        reviewBlock("ParserRelease", 0x405b7f, 0x405c25);
        reviewBlock("ModeParser", 0x4811fd, 0x4814f3);
        reviewBlock("SetParser", 0x4709aa, 0x4709cb);
        reviewBlock("GetParser", 0x408db0, 0x408dc8);
        reviewBlock("ParserCtor", 0x4db710, 0x4dbd8e);
        reviewBlock("HuntRead", 0x41c68d, 0x41c6ec);
        reviewBlock("HuntCall", 0x41cc27, 0x41cc34);
        reviewBlock("HuntDispatch", 0x4dd8c0, 0x4dd8de);
        reviewBlock("ModeReceiver", 0x47aca7, 0x47acb6);
        reviewBlock("ModeSubmit", 0x47ae36, 0x47ae4b);
        reviewBlock("ModeSelect", 0x4dc300, 0x4dc347);
        reviewBlock("HuntAllocate", 0x4f3630, 0x4f36a1);
        reviewBlock("HuntFree", 0x4dcdab, 0x4dcdde);
        reviewBlock("ModeOne", 0x4dc6ce, 0x4dc817);
        reviewBlock("ModeOneAllocate", 0x50d200, 0x50d2bc);
        reviewBlock("ReleaseSelect", 0x4dc8d0, 0x4dc8ef);
        reviewBlock("ReleaseRenderer", 0x4dd46c, 0x4dd4db);
        reviewBlock("ModeOneFree", 0x4dd4db, 0x4dd585);
        reviewBlock("ResetMode", 0x4dd809, 0x4dd821);
        reviewBlock("DeleteDouble", 0x529e20, 0x529e3e);
        reviewBlock("DestroyDouble", 0x528b50, 0x528bb5);
        reviewBlock("DestroyBase", 0x528ac0, 0x528ac7);
        reviewBlock("PostScan", 0x50ac17, 0x50ac52);
        reviewBlock("ResetCount", 0x4fe420, 0x4fe453);
        reviewBlock("Bind", 0x512a09, 0x512aec);
        println("Not verified");
        println("Runtime inputs, taken branches and execution history");
        println("Assumptions");
        println("Published entry point and x86 PE mapping. Static decoding only.");
    }
}
