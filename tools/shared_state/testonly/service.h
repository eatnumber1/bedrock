// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_
#define BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_

namespace bedrock {

// What the requests share: a field that is written at the start alone, and one
// that each request writes.
class Service {
 public:
  void Configure(int step);
  int Answer();

 private:
  int step_ = 1;
  int last_ = 0;
};

// Answers as often as `requests` says, and returns the last answer.
int Serve(Service &service, int requests);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_TESTONLY_SERVICE_H_
