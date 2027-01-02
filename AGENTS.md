# Stock Exchange Project Rules

Follow `.github/copilot-instructions.md` as the source of truth for architecture, domain rules, persistence, verification, and scope.

## Coding, Commenting, and Planning Style
- One function, one job: keep coordinator functions short and split distinct steps into small single-purpose helpers.
- Follow KISS without sacrificing code quality or robustness: keep code simple and direct while still validating inputs, handling real edge cases, and reporting errors cleanly.
- Use the right C++ feature for the job (`std::visit` + `Overloaded` for variants, `switch` for enums, small templates/cursor helpers when they remove duplication or manual offsets) instead of forcing `if/else` everywhere.
- Group headers and `.cpp` files in reading order by flow with short section comments (e.g., `// --- Write flow ---`, `// --- Replay flow ---`).
- Use plain, meaningful names without unexplained jargon (e.g., `executeTrade` over `executeFill`, `traded_quantity` over `fill_quantity`, `waiting_order` over `resting`).
- In `.cpp` files, start every function with a `/* ... */` comment **inside** the opening `{` explaining what it does (not above the signature). Match comment length to function size: 1 line for short/single-line functions, 2 lines for multi-step functions.
- Inside multi-step functions, add numbered `// 1. ...`, `// 2. ...` comments grouped by phase (e.g., `// Validation`).
- In `.hpp` files, comment only what is non-obvious (invariants, rules, edge cases, or jargon); skip comments that just restate the name. Keep any variable/alias comment to 1 line.
- When planning or explaining code, state concretely what already exists, who calls it, which exact files/functions change, and the flow in plain English (avoid abstract plans).

## Build and Test Note
- On WSL2 via `wsl.exe`, run separate `ctest -R <Pattern>` commands instead of `|` regexes so bash does not treat `|` as a pipe.
