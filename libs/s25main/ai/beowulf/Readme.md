# Design Decisions

* How to handle multiple disconnected road networks?
  Idea: could use an attribute in some of the agents (building planner?) that shows whether the warehouse is connected to the HQ, to a harbor or none of both

# Building Strategy

We have a construction agent that takes the global game state and a list of possible warehouses as input and returns
a construction action consisting of
* warehouse position to search for a build location
* building type to build



