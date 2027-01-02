\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
--------------------------- MODULE database_log ---------------------------
(***************************************************************************)
(* The log of a Database (bedrock/sqlite_database.h) stays short, though    *)
(* its readers keep their transactions and are never all idle.              *)
(*                                                                         *)
(* A reader says by a mark up to where it needs the log. SQLite has five:   *)
(* 0, which needs none of it, and four that the readers share (WAL_NREADER  *)
(* in wal.c, SQLite 3.53.4). A copy goes only as far as the oldest mark     *)
(* that is held, and the log starts over only if no mark of the four is.    *)
(*                                                                         *)
(* So a Write() that leaves the log long ends each transaction (EndReads),  *)
(* reads, ends each again and once more, copies the log, and ends each once *)
(* more (CopyLog).                                                         *)
(*                                                                         *)
(* Abstractions:                                                           *)
(*  - A state is the count of the commits in it, and the log's length too.  *)
(*  - A commit becomes visible in one step, and so does a begin, unless it  *)
(*    moves a mark. What a reader learns from the number of a state is      *)
(*    proved in bedrock/sqlite_proof/state_number_proof_test.cc.            *)
(*  - Each copy succeeds but for what readers hold.                         *)
(***************************************************************************)
EXTENDS Integers, FiniteSets, Sequences, TLC

CONSTANTS
    Readers,
    Marks,      \* the four: 1..4
    LastState,  \* the commits end there
    Limit,      \* a commit that leaves the log so long is followed by a copy
    Order,      \* what the writer does in a copy: a sequence of "ends", "reads"
                \* and one "copies"
    Mistake     \* "none", or what is done wrong

None == -1
Unused == -1  \* READMARK_NOT_USED: nobody shares it
NoReader == "none"
Writer == "writer"

VARIABLES
    shown,    \* the newest state
    base,     \* the state at which the log began
    copied,   \* the state up to which the database has the log
    mark,     \* of each mark: its state, held or not
    mover,    \* of each mark: who holds it alone, to move it
    does,     \* of each reader: "idle", "begins", "moves", "reads"
    holds,    \* of each reader: its mark, 0 or None
    sees,     \* of each reader: the state of its transaction
    at,       \* the writer's place in Order, 0 outside a copy
    step,     \* what it does there
    left,     \* the readers that EndReads has not been to
    asked,    \* whose body EndRead waits for
    safe      \* how far the copy goes

log == <<shown, base, copied>>
readers == <<does, holds, sees>>
writer == <<at, step, left, asked, safe>>
vars == <<log, mark, mover, readers, writer>>

Length == shown - base
\* Those of a log that starts over (walRestartHdr).
FreshMarks == [m \in Marks |-> IF m = 1 THEN 0 ELSE Unused]
Holders(m) == {r \in Readers : holds[r] = m}
IsFree(m) == Holders(m) = {} /\ mover[m] = NoReader

TypeOK ==
    /\ shown \in 1..LastState /\ base \in 1..shown /\ copied \in base..shown
    /\ mark \in [Marks -> {Unused} \cup 0..LastState]
    /\ mover \in [Marks -> Readers \cup {NoReader, Writer}]
    /\ does \in [Readers -> {"idle", "begins", "wants", "moves", "reads"}]
    /\ holds \in [Readers -> Marks \cup {0, None}]
    /\ sees \in [Readers -> 0..LastState]
    /\ at \in 0..Len(Order)
    /\ step \in {"idle", "ends", "reads", "moves", "copies", "copying"}
    /\ left \in SUBSET Readers /\ asked \in Readers \cup {NoReader}
    /\ safe \in 0..LastState

Init ==
    /\ shown = 1 /\ base = 1 /\ copied = 1
    /\ mark = FreshMarks /\ mover = [m \in Marks |-> NoReader]
    /\ does = [r \in Readers |-> "idle"]
    /\ holds = [r \in Readers |-> None] /\ sees = [r \in Readers |-> 0]
    /\ at = 0 /\ step = "idle" /\ left = {} /\ asked = NoReader /\ safe = 0

-----------------------------------------------------------------------------
(* To begin a transaction (walTryBeginRead).                               *)

\* The mark with the highest state, the last of them if there are more.
Highest == CHOOSE m \in Marks :
    \A n \in Marks : mark[n] < mark[m] \/ (mark[n] = mark[m] /\ n <= m)

\* The mark that it can share without another look: 0 if the database has all of
\* the log, or one that is at the newest state.
Good == IF copied = shown THEN 0 ELSE Highest
IsGood == copied = shown \/ mark[Highest] = shown

\* Else it tries to have one alone, from the first on, and moves it there.
Free == {m \in Marks : IsFree(m)}
First == CHOOSE m \in Free : \A n \in Free : m <= n

-----------------------------------------------------------------------------
(* Database::Read.                                                         *)

\* It goes on with the transaction of the last body if its number, which `sees`
\* stands for too, still is that of the newest state (BeginIfOld), or ends it.
Read(r) ==
    /\ does[r] = "idle"
    /\ IF sees[r] = shown
       THEN /\ does' = [does EXCEPT ![r] = "reads"]
            /\ UNCHANGED <<holds, sees>>
       ELSE /\ does' = [does EXCEPT ![r] = "begins"]
            /\ holds' = [holds EXCEPT ![r] = None]
            /\ sees' = [sees EXCEPT ![r] = 0]
    /\ UNCHANGED <<log, mark, mover, writer>>

\* Who finds its mark held alone tries again.
Share(r) ==
    /\ does[r] = "begins" /\ IsGood
    /\ IF Good = 0 THEN TRUE ELSE mover[Good] = NoReader
    /\ holds' = [holds EXCEPT ![r] = Good]
    /\ sees' = [sees EXCEPT ![r] = shown]
    /\ does' = [does EXCEPT ![r] = "reads"]
    /\ UNCHANGED <<log, mark, mover, writer>>

\* It has found no good one. There may be one by the time it tries to lock.
Want(r) ==
    /\ does[r] = "begins" /\ ~IsGood
    /\ sees' = [sees EXCEPT ![r] = shown]
    /\ does' = [does EXCEPT ![r] = "wants"]
    /\ UNCHANGED <<log, mark, mover, holds, writer>>

\* It has the mark alone for a moment. If it gets none, it shares the highest,
\* which is older, unless something was committed since.
Move(r) ==
    /\ does[r] = "wants"
    /\ IF Free # {}
       THEN /\ mover' = [mover EXCEPT ![First] = r]
            /\ does' = [does EXCEPT ![r] = "moves"]
            /\ UNCHANGED <<holds, sees>>
       ELSE /\ mover[Highest] = NoReader
            /\ IF sees[r] = shown
               THEN /\ holds' = [holds EXCEPT ![r] = Highest]
                    /\ does' = [does EXCEPT ![r] = "reads"]
                    /\ UNCHANGED sees
               ELSE /\ does' = [does EXCEPT ![r] = "begins"]
                    /\ sees' = [sees EXCEPT ![r] = 0]
                    /\ UNCHANGED holds
            /\ UNCHANGED mover
    /\ UNCHANGED <<log, mark, writer>>

\* It has moved it, and then begins again, unless nothing was committed since.
Moved(r) ==
    /\ does[r] = "moves"
    /\ \E m \in Marks :
           /\ mover[m] = r
           /\ mark' = [mark EXCEPT ![m] = sees[r]]
           /\ mover' = [mover EXCEPT ![m] = NoReader]
           /\ IF sees[r] = shown
              THEN /\ holds' = [holds EXCEPT ![r] = m]
                   /\ does' = [does EXCEPT ![r] = "reads"]
                   /\ UNCHANGED sees
              ELSE /\ does' = [does EXCEPT ![r] = "begins"]
                   /\ sees' = [sees EXCEPT ![r] = 0]
                   /\ UNCHANGED holds
    /\ UNCHANGED <<log, writer>>

\* BEGIN has opened a transaction, and the statement that takes its state fails.
\* It has no number then. The mistake is to leave it that of the last one, which
\* may be the newest: SQLite ends a transaction by itself after some failures.
Fail(r) ==
    /\ does[r] \in {"begins", "wants"}
    /\ does' = [does EXCEPT ![r] = "idle"]
    /\ sees' = [sees EXCEPT ![r] =
                   IF Mistake = "a failed begin has a number" /\ asked # r
                   THEN shown ELSE 0]
    /\ IF asked = r THEN asked' = NoReader /\ left' = left \ {r}
                    ELSE UNCHANGED <<asked, left>>
    /\ UNCHANGED <<log, mark, mover, holds, at, step, safe>>

\* The body returns, and the transaction stays (GiveBack), unless EndRead waits
\* for its end.
Return(r) ==
    /\ does[r] = "reads"
    /\ does' = [does EXCEPT ![r] = "idle"]
    /\ IF asked = r
       THEN /\ asked' = NoReader /\ left' = left \ {r}
            /\ IF Mistake = "a busy one goes on"
               THEN UNCHANGED <<holds, sees>>
               ELSE /\ holds' = [holds EXCEPT ![r] = None]
                    /\ sees' = [sees EXCEPT ![r] = 0]
       ELSE UNCHANGED <<asked, left, holds, sees>>
    /\ UNCHANGED <<log, mark, mover, at, step, safe>>

-----------------------------------------------------------------------------
(* Database::Write.                                                        *)

GoTo(place) ==
    LET next == IF place > Len(Order) THEN 0 ELSE place
    IN /\ at' = next
       /\ step' = IF next = 0 THEN "idle" ELSE Order[next]
       /\ left' = IF next # 0 /\ Order[next] = "ends" THEN Readers ELSE {}

\* The log starts over if the database has all of it and no mark is held
\* (walRestartLog). The Write() goes on if it is not long then.
Commit ==
    /\ step = "idle" /\ shown < LastState
    /\ shown' = shown + 1
    /\ LET starts_over == copied = shown /\ \A m \in Marks : IsFree(m)
           begin == IF starts_over THEN shown ELSE base
       IN /\ base' = begin
          /\ mark' = IF starts_over THEN FreshMarks ELSE mark
          /\ IF shown + 1 - begin < Limit
             THEN UNCHANGED <<at, step, left>>
             ELSE GoTo(1)
    /\ UNCHANGED <<copied, mover, readers, asked, safe>>

\* EndReads, one reader after another.
EndRead(r) ==
    /\ step = "ends" /\ asked = NoReader /\ r \in left
    /\ IF does[r] = "idle"
       THEN /\ left' = left \ {r}
            /\ IF Mistake = "an idle one goes on"
               THEN UNCHANGED <<holds, sees>>
               ELSE /\ holds' = [holds EXCEPT ![r] = None]
                    /\ sees' = [sees EXCEPT ![r] = 0]
            /\ UNCHANGED asked
       ELSE asked' = r /\ UNCHANGED <<left, holds, sees>>
    /\ UNCHANGED <<log, mark, mover, does, at, step, safe>>

Ended ==
    /\ step = "ends" /\ left = {} /\ GoTo(at + 1)
    /\ UNCHANGED <<log, mark, mover, readers, asked, safe>>

\* PRAGMA schema_version: a transaction that ends at once. What it leaves is a
\* mark at the newest state.
WriterReads ==
    /\ step = "reads"
    /\ IF ~IsGood /\ Free # {}
       THEN /\ mover' = [mover EXCEPT ![First] = Writer]
            /\ step' = "moves" /\ UNCHANGED <<at, left>>
       ELSE GoTo(at + 1) /\ UNCHANGED mover
    /\ UNCHANGED <<log, mark, readers, asked, safe>>

WriterMoved ==
    /\ step = "moves" /\ GoTo(at + 1)
    /\ \E m \in Marks : /\ mover[m] = Writer
                        /\ mark' = [mark EXCEPT ![m] = shown]
                        /\ mover' = [mover EXCEPT ![m] = NoReader]
    /\ UNCHANGED <<log, readers, asked, safe>>

\* A mark that is older and that somebody has, if only to move it, stops the
\* copy (walCheckpoint). It takes the others back, but for the first, which it
\* brings to the newest state. Who reads without the log stops it too.
Copy ==
    /\ step = "copies" /\ step' = "copying"
    /\ LET old == {m \in Marks : mark[m] # Unused /\ mark[m] < shown}
           stops == {m \in old : ~IsFree(m)}
       IN /\ safe' = IF Holders(0) # {} THEN copied
                     ELSE IF stops = {} THEN shown
                     ELSE CHOOSE s \in {mark[m] : m \in stops} :
                              \A m \in stops : s <= mark[m]
          /\ mark' = [m \in Marks |-> IF m \notin old \ stops THEN mark[m]
                                      ELSE IF m = 1 THEN shown ELSE Unused]
    /\ UNCHANGED <<log, mover, readers, at, left, asked>>

Copied ==
    /\ step = "copying"
    /\ copied' = IF safe > copied THEN safe ELSE copied
    /\ safe' = 0
    /\ GoTo(at + 1)
    /\ UNCHANGED <<shown, base, mark, mover, readers, asked>>

-----------------------------------------------------------------------------
WriterGoesOn ==
    Ended \/ WriterReads \/ WriterMoved \/ Copy \/ Copied

ReaderGoesOn(r) == Share(r) \/ Want(r) \/ Move(r) \/ Moved(r) \/ Return(r)

Next ==
    \/ Commit \/ WriterGoesOn
    \/ \E r \in Readers : EndRead(r) \/ Read(r) \/ Fail(r) \/ ReaderGoesOn(r)

Spec == Init /\ [][Next]_vars

\* Who waits for a mutex that is free again and again gets it at last.
FairSpec ==
    /\ Spec /\ WF_vars(WriterGoesOn)
    /\ \A r \in Readers : SF_vars(ReaderGoesOn(r)) /\ SF_vars(EndRead(r))

Symmetry == Permutations(Readers)

-----------------------------------------------------------------------------
\* No copy stops short. CopyLog would fail, and the next Write() with it.
CopiesAreWhole ==
    at > 0 /\ (\E i \in 1..(at - 1) : Order[i] = "copies") => copied = shown

\* A body has a state from its start: that of its number, whatever is committed.
BodiesHaveAState == \A r \in Readers : does[r] = "reads" => holds[r] # None

\* The log is never longer than what a copy follows.
LogIsBounded == Length <= Limit

\* Each Write() ends, and each Read(), however many others there are.
WriteEnds == step # "idle" ~> step = "idle"
ReadEnds == \A r \in Readers : does[r] # "idle" ~> does[r] = "idle"

\* A reader has to share a mark that is older than what it sees: violated where
\* that happens.
NoOldMarkShared ==
    \A r \in Readers : holds[r] \in Marks => mark[holds[r]] = sees[r]
=============================================================================
