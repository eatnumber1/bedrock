\* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
--------------------------- MODULE handoff_queue ---------------------------
(*
How bedrock/handoff_queue.h hands items from one thread to another without a
lock: README.md. A step is one access to what both use. That
each thread sees the steps of the other in this order is what the memory orders
there are for; the model does not show that they are enough.
*)
EXTENDS Naturals, Sequences

CONSTANTS Size,     \* the room of the queue
          Last,     \* how many items the first thread has
          Mistake   \* "none", or the name of a mistake that the model has

VARIABLES pushed, popped, items, signal, closed, lost,  \* what both use
          step, item,                                   \* of the first thread
          other, is_last, taken, told                   \* of the other

shared == <<pushed, popped, items, signal, closed, lost>>
first == <<step, item>>
second == <<other, is_last, taken, told>>
vars == <<shared, first, second>>

Slot(number) == number % Size

Init ==
  /\ pushed = 0
  /\ popped = 0
  /\ items = [s \in 0 .. Size - 1 |-> 0]
  /\ signal = FALSE
  /\ closed = FALSE
  /\ lost = 0
  /\ step = "look for room"
  /\ item = 1
  /\ other = "wait"
  /\ is_last = FALSE
  /\ taken = <<>>
  /\ told = 0

LookForRoom ==
  /\ step = "look for room"
  /\ item <= Last
  /\ IF pushed - popped = Size /\ Mistake # "never full"
     THEN /\ lost' = lost + 1
          /\ item' = item + 1
          /\ UNCHANGED step
     ELSE /\ step' = "fill"
          /\ UNCHANGED <<lost, item>>
  /\ UNCHANGED <<pushed, popped, items, signal, closed, second>>

Fill ==
  /\ step = "fill"
  /\ items' = [items EXCEPT ![Slot(pushed)] = item]
  /\ step' = "push"
  /\ UNCHANGED <<pushed, popped, signal, closed, lost, item, second>>

Push ==
  /\ step = "push"
  /\ pushed' = pushed + 1
  /\ step' = "signal"
  /\ UNCHANGED <<popped, items, signal, closed, lost, item, second>>

Signal ==
  /\ step = "signal"
  /\ signal' = (signal \/ Mistake # "no signal")
  /\ item' = item + 1
  /\ step' = "look for room"
  /\ UNCHANGED <<pushed, popped, items, closed, lost, second>>

Close ==
  /\ step = "look for room"
  /\ item > Last
  /\ closed' = TRUE
  /\ step' = "signal the end"
  /\ UNCHANGED <<pushed, popped, items, signal, lost, item, second>>

SignalEnd ==
  /\ step = "signal the end"
  /\ signal' = TRUE
  /\ step' = "over"
  /\ UNCHANGED <<pushed, popped, items, closed, lost, item, second>>

Wait ==
  /\ other = "wait"
  /\ signal
  /\ signal' = FALSE
  /\ other' = IF Mistake = "looks for the end last" THEN "take"
              ELSE "look for the end"
  /\ UNCHANGED <<pushed, popped, items, closed, lost, first, is_last, taken,
                 told>>

LookForEnd ==
  /\ other = "look for the end"
  /\ is_last' = closed
  /\ other' = IF Mistake = "looks for the end last" THEN "tell" ELSE "take"
  /\ UNCHANGED <<shared, first, taken, told>>

Take ==
  /\ other = "take"
  /\ IF popped = pushed
     THEN /\ other' = IF Mistake = "looks for the end last"
                      THEN "look for the end" ELSE "tell"
          /\ UNCHANGED taken
     ELSE /\ taken' = Append(taken, items[Slot(popped)])
          /\ other' = "pop"
  /\ UNCHANGED <<shared, first, is_last, told>>

\* The item is used until here.
Pop ==
  /\ other = "pop"
  /\ popped' = popped + 1
  /\ other' = "take"
  /\ UNCHANGED <<pushed, items, signal, closed, lost, first, is_last, taken,
                 told>>

Tell ==
  /\ other = "tell"
  /\ told' = told + lost
  /\ lost' = 0
  /\ other' = IF is_last THEN "over" ELSE "wait"
  /\ UNCHANGED <<pushed, popped, items, signal, closed, first, is_last, taken>>

Over == step = "over" /\ other = "over" /\ UNCHANGED vars

Next == LookForRoom \/ Fill \/ Push \/ Signal \/ Close \/ SignalEnd
        \/ Wait \/ LookForEnd \/ Take \/ Pop \/ Tell \/ Over

Spec == Init /\ [][Next]_vars /\ WF_vars(Next)

InOrder == \A i \in 2 .. Len(taken) : taken[i] > taken[i - 1]

\* What the other thread uses does not change meanwhile.
Untouched == other = "pop" => items[Slot(popped)] = taken[Len(taken)]

\* An item that waits has its signal, now or in the next step.
NoneForgotten ==
  (other = "wait" /\ ~signal /\ step # "signal") => popped = pushed

\* At the end each item was taken, or said to be lost.
AllThere == (other = "over") => Len(taken) + told = Last

Ends == <>(step = "over" /\ other = "over")
=============================================================================
