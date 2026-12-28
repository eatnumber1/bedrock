\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
--------------------------- MODULE compute_queue ---------------------------
(***************************************************************************)
(* The tasks of a bedrock::ComputeQueue: when one starts, runs and gives   *)
(* its room back.  README.md says what is modelled and what is not.        *)
(*                                                                         *)
(* A step is what a thread does while it holds the queue's lock, or one    *)
(* call that it makes without it.  Each names its function in              *)
(* bedrock/compute_queue.cc.                                               *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets

CONSTANTS
  Tasks,         \* What is submitted.
  Level,         \* [Tasks -> Levels]: the urgency, 1 for the most urgent.
  Bytes,         \* [Tasks -> Nat]: the memory that it says it takes.
  MostTasks,     \* [Levels -> Nat]: ComputeLimit::tasks.
  MostBytes,     \* [Levels -> Nat]: ComputeLimit::bytes.
  Mistake        \* "none", or a mistake that the model has to find.

Levels == 1..3

ASSUME /\ Level \in [Tasks -> Levels]
       /\ Bytes \in [Tasks -> Nat]
       /\ MostTasks \in [Levels -> Nat]
       /\ MostBytes \in [Levels -> Nat]
       \* As WithinLimits wants it.  The queue works without.
       /\ \A l \in 1..2 : /\ MostTasks[l] >= MostTasks[l + 1]
                          /\ MostBytes[l] >= MostBytes[l + 1]
       /\ Mistake \in {"none", "start one", "withdraw starts none",
                       "withdraw keeps the room", "others pass by",
                       "a large one waits", "forget who waits"}

VARIABLES
  task,     \* [Tasks -> ...]: "new", "waits", "given" to the pool, "runs",
            \* "ran" when its call has returned and its room is still taken,
            \* "done", "withdrawn".
  lines,    \* waiting_: [Levels -> the tasks that wait, in order].
  count,    \* running_.tasks
  bytes,    \* running_.bytes
  came,     \* All that was submitted, in order.  Only for InOrder.
  end       \* The destructor: "no", "waits", "over".

vars == <<task, lines, count, bytes, came, end>>

RECURSIVE Sum(_)
Sum(set) == IF set = {} THEN 0
            ELSE LET t == CHOOSE t \in set : TRUE
                 IN Bytes[t] + Sum(set \ {t})

\* Those whose room is taken.
Started == {t \in Tasks : task[t] \in {"given", "runs", "ran"}}
Settled(t) == task[t] \in {"done", "withdrawn"}

Init ==
  /\ task = [t \in Tasks |-> "new"]
  /\ lines = [l \in Levels |-> <<>>]
  /\ count = 0
  /\ bytes = 0
  /\ came = <<>>
  /\ end = "no"

-----------------------------------------------------------------------------
(* ComputeLine, for a state `s` of the queue: a step may start several.     *)

State == [task |-> task, lines |-> lines, count |-> count, bytes |-> bytes]

Without(line, t) == SelectSeq(line, LAMBDA other : other # t)

HasRoomFor(s, t) ==
  \/ s.count = 0 /\ Mistake # "a large one waits"
  \/ /\ s.count < MostTasks[Level[t]]
     /\ s.bytes + Bytes[t] <= MostBytes[Level[t]]

\* The first of the most urgent that wait, in a set that is empty if none does.
First(s) ==
  LET used == {l \in Levels : s.lines[l] # <<>>} IN
  IF used = {} THEN {}
  ELSE {Head(s.lines[CHOOSE l \in used : \A other \in used : l <= other])}

\* ComputeLine::Start: what may start now, in a set of one or none.
MayStart(s) ==
  IF Mistake = "others pass by"
    THEN LET fits == {t \in Tasks : s.task[t] = "waits" /\ HasRoomFor(s, t)}
         IN IF fits = {} THEN {} ELSE {CHOOSE t \in fits : TRUE}
    ELSE {t \in First(s) : HasRoomFor(s, t)}

\* The same for the step that takes `t`, which is then `to`.
Take(s, t, to) ==
  [task |-> [s.task EXCEPT ![t] = to],
   lines |-> [s.lines EXCEPT ![Level[t]] = Without(@, t)],
   count |-> s.count + 1,
   bytes |-> s.bytes + Bytes[t]]

\* ComputeQueue::StartAll.
RECURSIVE StartAll(_)
StartAll(s) ==
  IF MayStart(s) = {} THEN s
  ELSE StartAll(Take(s, CHOOSE t \in MayStart(s) : TRUE, "given"))

Finish(s, t) == [s EXCEPT !.count = @ - 1, !.bytes = @ - Bytes[t]]

Becomes(s) ==
  /\ task' = s.task
  /\ lines' = s.lines
  /\ count' = s.count
  /\ bytes' = s.bytes

-----------------------------------------------------------------------------
(* What the queue's user does.                                              *)

Submit(t) ==
  /\ end = "no"
  /\ task[t] = "new"
  /\ came' = Append(came, t)
  /\ LET added == [State EXCEPT !.task[t] = "waits",
                                !.lines[Level[t]] = Append(@, t)]
         next == MayStart(added)
     IN Becomes(IF next = {} THEN added
                ELSE Take(added, CHOOSE one \in next : TRUE, "given"))
  /\ UNCHANGED end

\* The pool gives back what it has not begun.
Withdraw(t) ==
  /\ end = "no"
  /\ task[t] \in {"waits", "given"}
  /\ LET gone == [State EXCEPT !.task[t] = "withdrawn",
                               !.lines[Level[t]] = Without(@, t)]
         rest == IF task[t] = "given" /\ Mistake # "withdraw keeps the room"
                   THEN Finish(gone, t) ELSE gone
     IN Becomes(IF Mistake = "withdraw starts none" THEN rest
                ELSE StartAll(rest))
  /\ UNCHANGED <<came, end>>

\* ~ComputeQueue.
Destroy ==
  /\ end = "no"
  /\ end' = "waits"
  /\ UNCHANGED <<task, lines, count, bytes, came>>

SeeNoneRuns ==
  /\ end = "waits"
  /\ count = 0
  /\ end' = "over"
  /\ UNCHANGED <<task, lines, count, bytes, came>>

-----------------------------------------------------------------------------
(* What a thread of the pool does, in Run.                                  *)

\* The pool takes all that it is given in the end (EveryWorkRuns in
\* blocking_pool.tla).  Where the system refuses it threads, that is so because
\* a thread gives the next task to the pool and returns (HandOn).
Begin(t) ==
  /\ task[t] = "given"
  /\ task' = [task EXCEPT ![t] = "runs"]
  /\ UNCHANGED <<lines, count, bytes, came, end>>

\* The call returns, as no task waits for another of the queue.
Return(t) ==
  /\ task[t] = "runs"
  /\ task' = [task EXCEPT ![t] = "ran"]
  /\ UNCHANGED <<lines, count, bytes, came, end>>

\* The thread has the lock: it goes on with the next, and gives the pool the
\* others for which there is room now.
GoOn(t) ==
  /\ task[t] = "ran"
  /\ LET left == Finish([State EXCEPT !.task[t] = "done"], t)
         next == MayStart(left)
         mine == IF next = {} \/ Mistake = "forget who waits" THEN left
                 ELSE Take(left, CHOOSE one \in next : TRUE, "runs")
     IN Becomes(IF Mistake \in {"start one", "forget who waits"} THEN mine
                ELSE StartAll(mine))
  /\ UNCHANGED <<came, end>>

\* The same where the pool lacks threads: it gets the next one too.
HandOn(t) ==
  /\ task[t] = "ran"
  /\ Becomes(StartAll(Finish([State EXCEPT !.task[t] = "done"], t)))
  /\ UNCHANGED <<came, end>>

-----------------------------------------------------------------------------
Steps(t) == Begin(t) \/ Return(t) \/ GoOn(t) \/ HandOn(t)

Next ==
  \/ \E t \in Tasks : Submit(t) \/ Withdraw(t) \/ Steps(t)
  \/ Destroy \/ SeeNoneRuns

Fairness == /\ \A t \in Tasks : WF_vars(Steps(t))
            /\ WF_vars(SeeNoneRuns)

Spec == Init /\ [][Next]_vars /\ Fairness

-----------------------------------------------------------------------------
TypeOK ==
  /\ task \in [Tasks -> {"new", "waits", "given", "runs", "ran", "done",
                         "withdrawn"}]
  /\ \A l \in Levels : \A i \in 1..Len(lines[l]) :
       task[lines[l][i]] = "waits" /\ Level[lines[l][i]] = l
  /\ end \in {"no", "waits", "over"}

\* What the queue counts is what runs.
CountsRight == count = Cardinality(Started) /\ bytes = Sum(Started)

\* The tasks of one urgency and of those below it take no more than its limit
\* together, so the rest is free for the more urgent.  One alone may take more.
WithinLimits ==
  \A l \in Levels :
    LET below == {t \in Started : Level[t] >= l} IN
    \/ Cardinality(below) <= 1
    \/ /\ Cardinality(below) <= MostTasks[l]
       /\ Sum(below) <= MostBytes[l]

\* The next task waits only for as long as there is no room for it.
RoomIsUsed ==
  \A t \in First(State) :
    /\ count > 0
    /\ \/ count >= MostTasks[Level[t]]
       \/ bytes + Bytes[t] > MostBytes[Level[t]]

\* Of one urgency, none starts before one that came earlier.
InOrder ==
  \A i, j \in 1..Len(came) :
    i < j /\ Level[came[i]] = Level[came[j]] /\ task[came[i]] = "waits"
    => task[came[j]] \in {"waits", "withdrawn"}

\* The destructor has waited for all.
NoneLeft == end = "over" => \A t \in Tasks : task[t] = "new" \/ Settled(t)

EveryTaskRuns ==
  \A t \in Tasks : task[t] \in {"waits", "given"} ~> Settled(t)

EndEnds == end = "waits" ~> end = "over"
=============================================================================
