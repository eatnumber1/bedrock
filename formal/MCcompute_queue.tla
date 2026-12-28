\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
-------------------------- MODULE MCcompute_queue --------------------------
(* What the configurations of compute_queue give its constants.            *)
EXTENDS compute_queue, TLC

CONSTANTS a, b1, b2, b3, b4

\* One that is awaited, and three of the background: two that fit together, and
\* one that takes more than all may.
MixedLevel == a :> 1 @@ b1 :> 3 @@ b2 :> 3 @@ b3 :> 3
MixedBytes == a :> 2 @@ b1 :> 1 @@ b2 :> 3 @@ b3 :> 9
MixedTasks == <<3, 2, 2>>
MixedMost == <<6, 4, 4>>

\* One of each urgency, and two more, with room for one at a time.
EachLevel == a :> 1 @@ b1 :> 2 @@ b2 :> 3 @@ b3 :> 1 @@ b4 :> 3
EachBytes == [t \in Tasks |-> 1]
OneTask == <<1, 1, 1>>
=============================================================================
