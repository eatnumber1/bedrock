\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
-------------------------- MODULE MCblocking_pool --------------------------
(* What the configurations of blocking_pool give its constants.            *)
EXTENDS blocking_pool

CONSTANTS w1, w2, w3, w4, t1, t2, t3, t4, t5, t6

WaitForNone == [w \in Works |-> {}]
\* Locks: the last work is the unlock that the others wait for.
WaitForLast ==
  LET last_work == IF w4 \in Works THEN w4 ELSE w3 IN
  [w \in Works |-> IF w = last_work THEN {} ELSE {last_work}]
=============================================================================
