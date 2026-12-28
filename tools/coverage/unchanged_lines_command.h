// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program unchanged_lines as a function, so that a project can have
// a program of its own that gives it the project's options first. That program
// stands alone: it can be copied, and needs no runfiles.
#ifndef BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_COMMAND_H_
#define BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_COMMAND_H_

#include <span>
#include <string>

namespace bedrock {

// The program unchanged_lines (unchanged_lines_main.cc) with these arguments:
// writes what it prints, and returns what it exits with.
int UnchangedLinesCommand(std::span<const std::string> arguments);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_COVERAGE_UNCHANGED_LINES_COMMAND_H_
