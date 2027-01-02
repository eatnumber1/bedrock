\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
-------------------------- MODULE MCdatabase_log --------------------------
(* What the configurations of database_log give its constants.            *)
EXTENDS database_log

\* Database::State::CopyLog.
CopyLog == <<"ends", "reads", "ends", "ends", "copies", "ends">>

\* It with each step left out.
\*
\* Without the third wait a copy stops short. The writer's read finds each mark
\* held: one at an old state, which readers share, and the others by readers
\* that are about to move them. So it leaves none at the newest state. During
\* the second wait a reader that it has already been to begins again, still
\* finds none free, and shares the old one. It holds that when the copy begins.
NoFirst == <<"reads", "ends", "ends", "copies", "ends">>
NoMark == <<"ends", "ends", "ends", "copies", "ends">>
NoThird == <<"ends", "reads", "ends", "copies", "ends">>
NoneAfter == <<"ends", "reads", "ends", "ends", "copies">>
=============================================================================
