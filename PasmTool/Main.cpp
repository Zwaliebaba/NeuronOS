// PasmTool/Main.cpp
//
// The front of the assembler (AGENTS.md §2, R13): it will read P-code's text form, hand the bytes to the Assembler
// library and write the component. For now it only calls the Assembler placeholder, so that the edge from this tool
// to its core is built and linked from the first commit. No file I/O yet.
#include "pch.h"
#include "Assembler/AssemblerSmoke.h"

int main()
{
  return Neuron::Assembler::AssemblerSmokeValue() == 5 ? 0 : 1;
}
