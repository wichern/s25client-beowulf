import s25py

print(s25py.version())

# Use the API (e.g., create an action)
action = s25py.Action()
action.type = s25py.ActionType.SetBuildingSite
print(action)
