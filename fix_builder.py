from pathlib import Path

p = Path(r"C:\MyOS\MyOS_C_Builder.py")
s = p.read_text(encoding="utf-8-sig")

old = '''name_entry.insert(0, "MyFirstApp")'''

new = '''name_entry.insert(0, "MyFirstApp")

build_button = ttk.Button(
    top,
    text="BUILD APPLICATION",
    command=build_application
)
build_button.pack(side="right", padx=10)'''

if old not in s:
    raise SystemExit("Could not find the application name field.")

s = s.replace(old, new, 1)

old_button = '''build_button = ttk.Button(
    root,
    text="BUILD APPLICATION",
    command=build_application
)
build_button.pack(fill="x", padx=20, pady=8)'''

if old_button not in s:
    raise SystemExit("Could not find the original Build button.")

s = s.replace(old_button, "", 1)

p.write_text(s, encoding="utf-8")

print("Builder interface fixed!")
print("Build button moved beside the application name.")