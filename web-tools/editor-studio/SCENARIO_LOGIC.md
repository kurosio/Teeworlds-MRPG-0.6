# Scenario logic

The components in the add menu are grouped by purpose; the search looks through all groups.
The available set depends on the scenario mode.

## Universal condition

The universal condition checks one of the following:

- the number of participants or alive players;
- the number of items;
- the state of a quest.

The comparison, the counting scope and the inversion change the meaning of the check.

## Transitions

Transitions are configured in the fields "Transition on completion" and "Transition on
timeout", or on the graph.

- **Waiting.** By default the condition waits until it is met. With a timeout greater than zero
  it ends through the failure branch. Zero means an unlimited wait.
- **"Decide immediately".** One check is performed and the success or failure branch is picked
  without waiting; the timeout is ignored. Without a corresponding transition the normal order
  of steps continues (or the common `next_step_id`). Old scenarios without this option keep
  waiting as before.
- **When a transition runs.** It runs when a **step** ends, not instantly in the middle of it.
  If several components define a transition, the first one in order is chosen. To make the
  decision unambiguous, put it into a separate step. The all/any/sequential settings and the
  step delay still affect the completion.
- **Where transitions are possible.** Only inside one event; different events start separately.
  Branches that are not set continue the normal order, so place the branches and their final
  transitions explicitly to avoid jumping into a neighbouring branch by accident.

## Examples

1. **Fork by key.** Universal condition: `item_count`, item "key", `>= 1`, "Decide
   immediately". Success → open door; failure → hint and end. Both branches may lead to a
   common finale.
2. **Timed rescue.** Check `alive_players_count >= 2`, timeout 60 seconds: met → reward,
   timeout → evacuation. The condition wins if it is met in the same tick in which the timer
   expired.
3. **Different encounters.** A random branch with a 30% chance leads to an ambush, otherwise to
   a merchant; then both branches go to a common step.
4. **Branching by quest.** Check of a completed quest with an immediate choice: show a short
   message to experienced players, a tutorial to the others.

## Replaying a step

To replay a step use transitions between different steps. Avoid endless loops without a wait
and an exit. An empty or invalid transition assignment can end the scenario: check the links
on the graph and with the editor validation.
