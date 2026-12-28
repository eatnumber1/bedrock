\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
--------------------------- MODULE blocking_pool ---------------------------
(***************************************************************************)
(* The threads of a bedrock::BlockingPool: when one starts, sleeps, is     *)
(* woken and ends.  README.md says what is modelled and what is not.       *)
(*                                                                         *)
(* A step is what a thread does while it holds the pool's lock, or one     *)
(* call that it makes without it.  Each names its function in              *)
(* bedrock/blocking_pool.cc.                                               *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets

CONSTANTS
  Works,         \* What is submitted.
  Threads,       \* The names for threads.  One is used again after its join.
  First,         \* The thread that Create starts.
  WaitsFor,      \* [Works -> SUBSET Works]: its call returns only once these
                 \* have run or are withdrawn, as a lock's does once the
                 \* unlock's has.
  MayRefuse,     \* Whether the system may refuse a thread, or its umask.
  MayWithdraw,   \* Whether works are withdrawn.
  MayEnd,        \* Whether the pool is destroyed.
  Mistake        \* "none", or a mistake that the model has to find.

ASSUME /\ First \in Threads
       /\ WaitsFor \in [Works -> SUBSET Works]
       /\ {MayRefuse, MayWithdraw, MayEnd} \subseteq BOOLEAN
       /\ Mistake \in {"none", "start none", "start after the call",
                       "forget a refusal", "all may time out",
                       "wake nobody", "end without a handle",
                       "count no woken thread", "end with work"}

VARIABLES
  work,     \* [Works -> ...]: "new", "waiting", "begun", "done", "withdrawn".
  queue,    \* waiting_: the works that no thread has.
  pc,       \* [Threads -> ...]: where the thread is.  "none" before its start
            \* and after its join, "begins" until Arrive, "sleeps" once
            \* idle_ counts it,
            \* "woken", "looks" from the end of its call (BindNearCaller) until
            \* it takes the lock for more work, "starts" while it starts
            \* another, "records" and "refused" before it notes how that went,
            \* "calls", "leaves" once it is to end, "joins" the one that ended
            \* before it, "gone".
  has,      \* [Threads -> work]: what it took.
  other,    \* [Threads -> thread]: the one that it started, or joins.
  idle,     \* idle_free_ and idle_near_: the threads that sleep, the last to
            \* do so at the end.
  coming,   \* coming_: threads that are started or woken, and have not looked
            \* for work since.
  count,    \* threads_: those that have not left.
  handles,  \* The threads whose Worker::thread is set.
  last,     \* ended_: the last thread that left, which nobody has joined.
  end,      \* The destructor: "no", "waits" for the threads, "joins", "over".
  most      \* The most threads that had a work at one time.  Only for
            \* FewThreads.

vars == <<work, queue, pc, has, other, idle, coming, count, handles, last,
          end, most>>

None == "none"
Range(f) == {f[i] : i \in DOMAIN f}
Settled(w) == work[w] \in {"done", "withdrawn"}

\* The threads that have a work, or had one and have not come back for more.
Busy == {t \in Threads :
           pc[t] \in {"looks", "starts", "records", "refused", "calls"}}

Init ==
  /\ work = [w \in Works |-> "new"]
  /\ queue = <<>>
  /\ pc = [t \in Threads |-> IF t = First THEN "begins" ELSE "none"]
  /\ has = [t \in Threads |-> None]
  /\ other = [t \in Threads |-> None]
  /\ idle = <<>>
  /\ coming = 1
  /\ count = 1
  /\ handles = {First}
  /\ last = None
  /\ end = "no"
  /\ most = 0

-----------------------------------------------------------------------------
(* What the pool's user does.                                               *)

\* WakeOne.  Any thread that sleeps: which one TakeBestFor takes, by the CPU of
\* the caller and by who slept last, is a matter of speed.
Wake ==
  IF idle = <<>> \/ Mistake = "wake nobody"
    THEN UNCHANGED <<idle, pc, coming>>
    ELSE \E t \in Range(idle) :
           /\ idle' = SelectSeq(idle, LAMBDA sleeper : sleeper # t)
           /\ pc' = [pc EXCEPT ![t] = "woken"]
           /\ coming' = coming + 1

Submit(w) ==
  /\ work[w] = "new"
  /\ end = "no"
  /\ work' = [work EXCEPT ![w] = "waiting"]
  /\ queue' = Append(queue, w)
  /\ Wake
  /\ UNCHANGED <<has, other, count, handles, last, end, most>>

Withdraw(w) ==
  /\ MayWithdraw
  /\ end = "no"
  /\ work[w] = "waiting"
  /\ work' = [work EXCEPT ![w] = "withdrawn"]
  /\ queue' = SelectSeq(queue, LAMBDA other_work : other_work # w)
  /\ UNCHANGED <<pc, has, other, idle, coming, count, handles, last, end, most>>

\* ~BlockingPool.  No call waits for what is never submitted.
Destroy ==
  /\ MayEnd
  /\ end = "no"
  /\ \A w \in Works : work[w] # "new" =>
       \A needed \in WaitsFor[w] : work[needed] # "new"
  /\ end' = "waits"
  /\ pc' = [t \in Threads |-> IF t \in Range(idle) THEN "woken" ELSE pc[t]]
  /\ coming' = coming + Len(idle)
  /\ idle' = <<>>
  /\ UNCHANGED <<work, queue, has, other, count, handles, last, most>>

\* ~BlockingPool has seen that no thread is left.
SeeNoThread ==
  /\ end = "waits"
  /\ count = 0
  /\ end' = "joins"
  /\ UNCHANGED <<work, queue, pc, has, other, idle, coming, count, handles,
                 last, most>>

\* The end of ended_, which joins.
JoinLast ==
  /\ end = "joins"
  /\ pc[last] = "gone"
  /\ end' = "over"
  /\ pc' = [pc EXCEPT ![last] = "none"]
  /\ last' = None
  /\ UNCHANGED <<work, queue, has, other, idle, coming, count, handles, most>>

-----------------------------------------------------------------------------
(* What a thread of the pool does.                                          *)

\* Take, once the thread has the lock.  `now` is coming_ without this thread.
Look(t, now) ==
  IF queue # <<>> /\ ~(Mistake = "end with work" /\ end # "no")
    THEN LET w == Head(queue)
             ready == IF Mistake = "count no woken thread" THEN 0 ELSE now
             start == idle = <<>> /\ ready = 0 /\ Mistake # "start none"
         IN
         /\ queue' = Tail(queue)
         /\ work' = [work EXCEPT ![w] = "begun"]
         /\ has' = [has EXCEPT ![t] = w]
         /\ pc' = [pc EXCEPT ![t] =
                     IF start /\ Mistake # "start after the call"
                       THEN "starts" ELSE "calls"]
         /\ coming' = IF pc'[t] = "starts" THEN now + 1 ELSE now
         /\ count' = IF pc'[t] = "starts" THEN count + 1 ELSE count
         /\ most' = LET busy == Cardinality(Busy \cup {t}) IN
                    IF busy > most THEN busy ELSE most
         /\ UNCHANGED idle
    ELSE /\ IF end # "no"
              THEN /\ pc' = [pc EXCEPT ![t] = "leaves"]
                   /\ UNCHANGED idle
              ELSE /\ pc' = [pc EXCEPT ![t] = "sleeps"]
                   /\ idle' = Append(idle, t)
         /\ coming' = now
         /\ UNCHANGED <<queue, work, has, count, most>>

\* Run's beginning and Take, with an umask of the thread's own.
Arrive(t) ==
  /\ pc[t] = "begins"
  /\ Look(t, coming - 1)
  /\ UNCHANGED <<other, handles, last, end>>

\* The same without, as unshare(2) gives it with ENOMEM.
ArriveRefused(t) ==
  /\ MayRefuse
  /\ t # First
  /\ pc[t] = "begins"
  /\ pc' = [pc EXCEPT ![t] = "leaves"]
  /\ coming' = coming - 1
  /\ UNCHANGED <<work, queue, has, other, idle, count, handles, last, end,
                 most>>

\* WaitUntilWoken returns because of WakeOne.
Awake(t) ==
  /\ pc[t] = "woken"
  /\ Look(t, coming - 1)
  /\ UNCHANGED <<other, handles, last, end>>

\* WaitUntilWoken returns because of kIdleTime.  The only thread that sleeps
\* goes on.  In the code the first to sleep has no timeout either, until it is
\* woken.
TimeOut(t) ==
  /\ pc[t] = "sleeps"
  /\ \/ Len(idle) > 1
     \/ Mistake = "all may time out"
  /\ idle' = SelectSeq(idle, LAMBDA sleeper : sleeper # t)
  /\ pc' = [pc EXCEPT ![t] = "leaves"]
  /\ UNCHANGED <<work, queue, has, other, coming, count, handles, last, end,
                 most>>

\* Thread::Start.
Start(t) ==
  /\ pc[t] = "starts"
  /\ \/ \E new \in Threads :
          /\ pc[new] = "none"
          \* Any would do.
          /\ new = CHOOSE one \in Threads : pc[one] = "none"
          /\ pc' = [pc EXCEPT ![t] = "records", ![new] = "begins"]
          /\ other' = [other EXCEPT ![t] = new]
     \/ /\ MayRefuse
        /\ pc' = [pc EXCEPT ![t] = "refused"]
        /\ UNCHANGED other
  /\ UNCHANGED <<work, queue, has, idle, coming, count, handles, last, end,
                 most>>

\* StartAnother, once the thread is there.
Record(t) ==
  /\ pc[t] = "records"
  /\ handles' = handles \cup {other[t]}
  /\ other' = [other EXCEPT ![t] = None]
  /\ pc' = [pc EXCEPT ![t] = "calls"]
  /\ UNCHANGED <<work, queue, has, idle, coming, count, last, end, most>>

\* StartAnother, once the system has refused it.
RecordRefusal(t) ==
  /\ pc[t] = "refused"
  /\ coming' = IF Mistake = "forget a refusal" THEN coming ELSE coming - 1
  /\ count' = count - 1
  /\ pc' = [pc EXCEPT ![t] = "calls"]
  /\ UNCHANGED <<work, queue, has, other, idle, handles, last, end, most>>

\* The call returns.
Return(t) ==
  /\ pc[t] = "calls"
  /\ \A w \in WaitsFor[has[t]] : Settled(w)
  /\ work' = [work EXCEPT ![has[t]] = "done"]
  /\ has' = [has EXCEPT ![t] = None]
  /\ pc' = [pc EXCEPT ![t] = "looks"]
  /\ UNCHANGED <<queue, other, idle, coming, count, handles, last, end, most>>

LookAgain(t) ==
  /\ pc[t] = "looks"
  /\ Look(t, coming)
  /\ UNCHANGED <<other, handles, last, end>>

\* Leave, which first waits for the thread's own handle.
Leave(t) ==
  /\ pc[t] = "leaves"
  /\ t \in handles \/ Mistake = "end without a handle"
  /\ count' = count - 1
  /\ last' = t
  /\ other' = [other EXCEPT ![t] = last]
  /\ pc' = [pc EXCEPT ![t] = "joins"]
  /\ UNCHANGED <<work, queue, has, idle, coming, handles, end, most>>

\* The end of the Worker that Leave gave back.
Join(t) ==
  /\ pc[t] = "joins"
  /\ other[t] # None => pc[other[t]] = "gone"
  /\ pc' = [u \in Threads |-> IF u = t THEN "gone"
                              ELSE IF u = other[t] THEN "none" ELSE pc[u]]
  /\ handles' = handles \ {other[t]}
  /\ other' = [other EXCEPT ![t] = None]
  /\ UNCHANGED <<work, queue, has, idle, coming, count, last, end, most>>

-----------------------------------------------------------------------------
\* What a thread does in the end, if it is not in a call for ever.
Steps(t) ==
  \/ Arrive(t) \/ Awake(t) \/ Start(t) \/ Record(t) \/ RecordRefusal(t)
  \/ Return(t) \/ LookAgain(t) \/ Leave(t) \/ Join(t)

Next ==
  \/ \E w \in Works : Submit(w) \/ Withdraw(w)
  \/ Destroy \/ SeeNoThread \/ JoinLast
  \/ \E t \in Threads : Steps(t) \/ ArriveRefused(t) \/ TimeOut(t)

\* No fairness of TimeOut: only Shrinks may depend on the time.  What a call
\* waits for is submitted in the end.
Fairness ==
  /\ \A w \in Works : WF_vars(Submit(w))
  /\ WF_vars(SeeNoThread) /\ WF_vars(JoinLast)
  /\ \A t \in Threads : WF_vars(Steps(t))

Spec == Init /\ [][Next]_vars /\ Fairness
SpecWithTime == Spec /\ \A t \in Threads : WF_vars(TimeOut(t))

-----------------------------------------------------------------------------
TypeOK ==
  /\ work \in [Works -> {"new", "waiting", "begun", "done", "withdrawn"}]
  /\ pc \in [Threads -> {"none", "begins", "sleeps", "woken", "looks",
                         "starts", "records", "refused", "calls", "leaves",
                         "joins", "gone"}]
  /\ coming \in Nat
  /\ count \in Nat
  /\ Range(idle) = {t \in Threads : pc[t] = "sleeps"}

\* There are names enough: a start waits for none.
NamesEnough == (\E t \in Threads : pc[t] = "starts") =>
                 \E t \in Threads : pc[t] = "none"

\* While no thread is refused, waiting work has a thread on its way: one that
\* is started or woken, or has just come back from a call.
ThreadOnItsWay ==
  queue # <<>> => coming > 0 \/ \E t \in Threads : pc[t] = "looks"

\* What `coming` counts is there.
ComingRight ==
  coming = Cardinality({t \in Threads :
                          pc[t] \in {"begins", "woken", "starts", "refused"}})

\* But for those that are ending, never more threads than were busy at one
\* time, and one.  A thread whose call has returned is busy until it looks for
\* more work.
FewThreads ==
  Cardinality({t \in Threads : pc[t] \notin
                 {"none", "leaves", "joins", "gone"}}) <= most + 1

\* No thread is left without a join, and none uses the pool after its end.
AllJoined == end = "over" => \A t \in Threads : pc[t] = "none"

\* The handle of each thread that is joined is known.
JoinsKnown ==
  /\ \A t \in Threads :
       pc[t] = "joins" /\ other[t] # None => other[t] \in handles
  /\ last # None => last \in handles

\* A thread stays, so that a later work has one.
OneStays == end = "no" => count > 0

EveryWorkRuns ==
  \A w \in Works : work[w] = "waiting" ~> Settled(w)

EndEnds == end = "waits" ~> end = "over"

\* Once no more work comes, one thread is left.
Shrinks ==
  <>[](\A w \in Works : work[w] # "waiting" /\ work[w] # "begun")
  => <>[](end = "no" => Cardinality({t \in Threads :
                                       pc[t] \notin {"none", "gone"}}) = 1)
=============================================================================
