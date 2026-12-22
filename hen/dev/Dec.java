import ghidra.app.script.GhidraScript; import ghidra.app.decompiler.*; import ghidra.program.model.address.*; import ghidra.program.model.listing.*; import ghidra.program.model.lang.*; import java.math.BigInteger; import java.io.*;
public class Dec extends GhidraScript { public void run() throws Exception {
 Register r2=currentProgram.getRegister("r2"); Address lo=toAddr(0x8000000000000000L), hi=toAddr(0x80000000002fffffL);
 currentProgram.getProgramContext().setValue(r2,lo,hi,new BigInteger("800000000034fbb0",16));
 DecompInterface di=new DecompInterface(); di.openProgram(currentProgram);
 String[] a=getScriptArgs(); PrintWriter w=new PrintWriter(new FileWriter(a[0]));
 for(int i=1;i<a.length;i++){ Address x=toAddr(0x8000000000000000L+Long.parseLong(a[i],16)); disassemble(x); Function f=getFunctionAt(x); if(f==null) f=createFunction(x,"FUN_"+a[i]);
  if(f==null){w.println("// no function "+a[i]);continue;} DecompileResults r=di.decompileFunction(f,30,monitor); w.println("// ==== "+a[i]+" size "+f.getBody().getNumAddresses()); w.println(r.getDecompiledFunction()!=null?r.getDecompiledFunction().getC():r.getErrorMessage()); }
 w.close(); }}
