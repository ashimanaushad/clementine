# Clementine — Project Brief and Claude Code Instructions

> **Purpose:** This file gives a coding agent (Claude Code or another repository-aware agent) the project context, intended architecture, implementation direction, and working rules. Read this before modifying the repository.

## 1. Project identity

**Project name:** Clementine  
**Project title:** Clementine: A Collaborative, TUI-Oriented Modal Text Editor  
**Primary implementation language:** Rust
**Target environment:** Linux/Unix terminal, including remote use through SSH.

Clementine is a terminal-native collaborative text editor. Multiple users should be able to join one shared editing session from separate terminal client instances. Users may connect locally or remotely to the host using SSH. The editor should provide keyboard-driven modal editing, a shared document view, and independent cursor positions for each user.

This is a terminal application, not a browser-based editor or a GUI application.

## 2. Core idea and intended user experience

A host runs a Clementine session. Each participant starts a client and joins that session. Every client displays the shared document. When a participant performs an edit, the request is sent to the session process; the session processes the operation and sends the resulting document update to the connected clients. Each participant should have an independently represented cursor.

The session process starts with `clementine --serve [SOCKET_PATH]` (or the
`--new` alias). Protocol clients connect to its Unix socket through the
`SessionClient` API; the TUI join command is future integration work.

### Main capabilities in scope

1. Terminal-based text editor (TUI).
2. Modal editing with:
   - Normal mode
   - Insert mode
   - Command mode
3. Rope-based document representation.
4. Text insertion, deletion, and replacement.
5. Multiple clients joining a shared editing session.
6. Synchronization of document updates between connected clients.
7. Consistent shared document state.
8. Independent cursor positions for different users.
9. Client-to-session communication using IPC / Unix Domain Sockets.
10. Document loading and saving.
11. Command history, undo/redo, and operation history as described in the system design.
12. Persistence support, including snapshots, operation logs, periodic flushing, and recovery/restoration where feasible.

## 3. Architecture

The system has three high-level parts:

1. **Client interfaces**
2. **Inter-process communication (IPC) layer**
3. **Centralized Session Process and its internal modules**

### 3.1 Client interface

Each client should contain logically separate components:

- **Input handler:** captures keyboard input.
- **Editor buffer / viewport:** displays the document content available to the client.
- **Command processor:** interprets editor actions and creates editing requests.
- **IPC client stub:** sends requests to the Session Process and receives responses/updates.
- **Renderer:** updates the terminal display, including the document and user cursors.

The client should not independently become the authority for the shared document. The central session is responsible for processing shared editing operations.

### 3.2 IPC layer

The project report specifies Unix Domain Sockets for communication between client processes and the Session Process. The IPC mechanism is message-based and transfers client requests to the session and responses/updates back to clients.

Use a clearly defined message protocol. Do not send arbitrary unstructured strings if a robust message format can be defined. Handle partial reads/writes, message boundaries, disconnects, and errors.

The report also mentions IPC or POSIX sockets in its requirements. Its detailed architecture specifically describes **Unix Domain Sockets**. Prefer Unix Domain Sockets for the local client-to-session communication unless the project owner explicitly changes this decision.

### 3.3 Centralized Session Process

The Session Process coordinates the editing session, manages client communication, and maintains document and operation state. Its internal modules are:

- IPC server and dispatcher
- Editing Engine and Rope
- Command and Undo Store
- Persistent Layer

#### IPC server and dispatcher

Responsibilities:

- Accept client connections.
- Register connected clients.
- Receive client requests.
- Dispatch requests to the appropriate module.
- Manage session communication.
- Route responses and document updates to clients.

#### Editing Engine and Rope

Responsibilities:

- Maintain the shared document state.
- Implement Rope-based document representation.
- Support insert, delete, and replace operations.
- Manage document positions/indexing.
- Provide access to document content.

#### Command and Undo Store

Responsibilities:

- Maintain command log.
- Maintain undo and redo stacks.
- Record operation history.
- Manage checkpoints.
- Support state validation.

#### Persistent Layer

Responsibilities:

- Load existing documents.
- Save the current document.
- Store snapshots and operation logs.
- Perform periodic flushing.
- Support recovery/restoration.
- Handle file input/output.

## 4. End-to-end editing flow

Implement the request/processing/response flow below:

1. A user performs an editing action in a client terminal.
2. The client input handler captures the action.
3. The command processor converts it into an editing request.
4. The IPC client sends the request through the Unix Domain Socket.
5. The Session Process IPC server receives the request.
6. The dispatcher validates and routes the request.
7. The Editing Engine applies the operation to the Rope document.
8. The Command and Undo Store records the operation and updates history.
9. The Persistent Layer performs required storage work according to the persistence policy.
10. The Session Process sends the updated state or update message to connected clients.
11. Each client updates its local display and renders the current document and cursor positions.

The project report describes this as the end-to-end workflow. Keep module boundaries clear so each stage can be tested independently.

## 5. Technology direction

### Current direction

- **Language:** Rust (2021 edition, minimum Rust 1.75).
- **Platform:** Linux/Unix terminal.
- **Terminal UI:** ncursesw through a small FFI adapter.
- **IPC:** Unix Domain Sockets for local session communication.
- **Text model:** persistent, balanced Rope with UTF-8 byte offsets.
- **Persistence:** Rust standard library file I/O when implemented.
- **Build:** Cargo.

The project owner selected Rust on 2026-12-31. The existing C modules were
ported to Rust. The terminal adapter still links the system ncursesw library.

### Build and run

Install Rust 1.75 or newer and the ncurses development library
(`libncurses-dev` on Ubuntu). Python 3 is needed for the PTY tests.

```sh
cargo build
cargo run
cargo test
CLEMENTINE_BIN="$PWD/target/debug/clementine" python3 tests/smoke_test.py
CLEMENTINE_BIN="$PWD/target/debug/clementine" python3 tests/test_ui.py
```

Start an authoritative session in the foreground with:

```sh
clementine --serve [SOCKET_PATH]
```

`--new` is an alias for `--serve`. The default socket is
`/tmp/clementine.sock`; pass a different path to run another local session.
The socket's parent directory must already exist, and the server will fail if
the path already exists rather than removing an unknown file. The socket is
created with owner-only (`0600`) permissions and removed on orderly shutdown.
SIGINT and SIGTERM request orderly shutdown. The server starts with an empty
document; document loading and durable persistence remain future work.

The `SessionClient` API is the protocol test client used by the integration
tests. Those tests run two clients against one server, check revision ordering
and final text, and exercise disconnect cleanup before TUI integration.

Use `i` to enter Insert mode, Escape to return to Normal, and `:q` or
`:q!` to quit. The current editor holds a local, unsaved document.

### Rust implementation guidance

- Keep modules small and expose typed results for expected errors.
- Use owned data and borrowed slices to make lifetimes explicit.
- Keep unsafe code confined to the terminal adapter and document its invariants.
- Keep protocol encoding explicit and versioned when IPC is implemented.
- Run Cargo tests and the terminal PTY tests for changes to the editor.

## 6. Source layout

```text
Cargo.toml
src/
  main.rs             application entry point
  lib.rs              module exports
  rope.rs             balanced text storage
  engine.rs           document edits and revisions
  text_position.rs    byte/code-point position conversion
  cursor.rs           cursor movement
  keymap.rs           modal input translation
  ui.rs               ncurses adapter and local controller
tests/
  rope.rs             Rope tests
  engine.rs           engine and navigation tests
  smoke_test.py       terminal startup and limits
  test_ui.py          terminal editing interactions
```

Session IPC and centralized collaboration are implemented in the library.
The command line can start the session process; the TUI still runs as a local
editor and is not yet connected to a session.

## 7. Development sequence

Implement incrementally. Do not attempt the entire collaborative editor in one step.

### Phase 0 — Repository inspection and plan

- Inspect the current source tree, README, build scripts, and existing code.
- Identify what is already implemented.
- Do not overwrite or replace working code without explaining why.
- Report the current state and propose a small, ordered implementation plan.

### Phase 1 — Terminal foundation

- Create a minimal Rust terminal application.
- Read keyboard input.
- Display a text buffer and cursor.
- Handle terminal resize and clean terminal restoration.
- Add a basic build command.

**Deliverable:** a working single-user terminal editor shell.

### Phase 2 — Rope integration

- **P3.1 — API and indexing contract:** finalize byte offsets, ranges, UTF-8/NUL and line-ending behavior, public signatures, errors, limits, ownership, and contract-test expectations. This stage adds the public header and documentation only.
- **P3.2+ — Rope implementation:** choose and implement the internal representation, balancing, and node operations; add executable unit tests and deterministic allocation-failure checks.
- **Later integration:** connect Rope operations to the editor buffer and resolve how UTF-8 byte offsets map to cursor columns and terminal display cells.

**Deliverable:** a tested Rope library integrated with the editor buffer.

Cargo builds the Rust modules and runs their tests.

### Phase 3 — Modal editor

- Implement Normal, Insert, and Command modes.
- Add basic navigation and text editing commands.
- Keep input handling separate from document operations.
- Test mode transitions and editing behavior.

**Deliverable:** a usable single-user modal terminal editor.

### Phase 4 — Session and IPC

- Define the session lifecycle and client join/leave behavior.
- Define a message protocol for client requests and server responses.
- Implement the Unix Domain Socket server and client.
- Add connection registration, request dispatch, error handling, and disconnect cleanup.
- Begin with a small number of clients and a minimal set of operations.

**Deliverable:** multiple client processes can connect to one session and exchange messages.

### Phase 5 — Shared editing and collaborative UI

- Route document edits through the central Session Process.
- Broadcast accepted document updates to connected clients.
- Keep document state consistent across clients.
- Maintain a separate cursor position for each user.
- Render remote cursors and document changes in each client.

**Deliverable:** multiple clients see a synchronized shared document and independent cursors.

### Phase 6 — History and persistence

- Add command history and undo/redo.
- Add document loading and saving.
- Add snapshots and operation logs.
- Add periodic flushing and recovery/restoration as appropriate.

**Deliverable:** editing history and document persistence work with the session.

### Phase 7 — Integration and evaluation

Test at least:

- Single-client editing.
- Two or more clients joining the same session.
- Insert/delete/replace operations.
- Edits made by different clients.
- Synchronization and document consistency.
- Independent cursor positions.
- Client join/leave and unexpected disconnect.
- Save, close, and reload.
- Undo/redo behavior.
- Performance and responsiveness, including remote SSH use.

**Deliverable:** integrated prototype, automated tests, and basic performance measurements.

## 8. Important design decisions that must not be guessed

The project report establishes the high-level architecture and requirements, but it does not fully specify every implementation detail. Before implementing these areas, inspect the repository and either propose a decision or ask the project owner.

1. **Concurrent edit ordering:** The design uses a centralized Session Process, but the exact ordering and conflict-handling policy for near-simultaneous edits must be specified. Do not claim that the system uses CRDT unless explicitly approved.
2. **Position model:** Decide and document whether edit positions are byte offsets, Unicode character offsets, or another representation. Keep Rope indexing and cursor indexing consistent.
3. **Protocol format:** Define message types, fields, lengths, and error responses before building multiple modules around the protocol.
4. **Client identity and cursor metadata:** Define how clients receive an identifier and how cursor updates are represented.
5. **Undo semantics:** Decide whether undo is per-user or session-wide and how it behaves when other users have edited the document.
6. **Persistence policy:** Define when snapshots/logs are written and how recovery is performed.
7. **Session discovery and socket path:** Define how a joining client finds the correct socket and how stale socket files are handled.
8. **Terminal library:** Confirm whether `ncurses` or another approach is already selected in the repository.

If a design decision is not documented, mark it as **OPEN DESIGN DECISION** and present options with trade-offs. Do not silently invent a requirement.

## 9. Explicit scope boundaries

- The core project is a collaborative terminal text editor.
- SSH is the remote access method to the host; it is not itself the document synchronization protocol.
- The designed client/session communication is local IPC using Unix Domain Sockets.
- The shared document is managed by the centralized Session Process.
- Rope is the planned document representation.
- CRDT is discussed in the literature review, but it is **not established as a required implementation component** in the current project architecture. Do not add CRDT/Fugue/Yjs or replica-based synchronization unless the project owner explicitly requests a change.
- AI-based debugging, AI code generation, and AI agents are not part of the current confirmed core requirements. Do not add them to the implementation scope unless explicitly requested.

## 10. Working instructions for Claude Code

When working in this repository:

1. Read this file and inspect the repository before making changes.
2. Summarize the existing implementation before proposing modifications.
3. Work in small, reviewable steps.
4. Use Rust for implementation.
5. Follow the module boundaries in the architecture.
6. Document public Rust APIs and module contracts.
7. Add tests alongside each core module.
8. Compile with useful warnings enabled; fix warnings rather than hiding them.
9. Do not introduce unnecessary dependencies.
10. Do not delete, rename, or rewrite existing files without explaining the reason.
11. Do not claim a feature is complete unless it builds and has been tested.
12. When a requirement is ambiguous, stop and report the ambiguity instead of guessing.
13. After each task, report:
    - files created/modified,
    - functionality implemented,
    - build/test commands run,
    - test results,
    - known limitations,
    - next recommended task.

### First task for the agent

**Do not start by generating the whole application.**

First inspect the repository and return:

1. Current directory/file structure.
2. Existing language, build system, and dependencies.
3. Existing implemented functionality.
4. Missing modules compared with this specification.
5. Any conflicts between existing code and this specification.
6. A phased implementation plan that reuses existing code.

Wait for approval before making large architectural changes.

---

# 11. Additional Feature Candidates and Roadmap Planning Requirements

> **Important:** This section extends the existing project brief. It does not automatically make every proposed enhancement a mandatory core requirement. The roadmap agent must inspect the repository, evaluate feasibility, and classify each item as Core, Recommended, Experimental/Optional, or Deferred. Preserve the existing architecture unless a change is explicitly approved.

## 11.1 Role-Based Access Control (RBAC): Host / Editor / Viewer

### Motivation

A collaborative editor where every connected participant can edit equally is not ideal for teaching, demonstrations, code reviews, interviews, or guided collaborative sessions. A host-controlled role system would allow some participants to edit while others observe without accidentally changing the shared document.

### Proposed roles

Add a role enum to the session-side client representation. The proposed roles are:

- `HOST`: Owns or controls the session and can manage participant roles. The host can edit the document.
- `EDITOR`: Can submit permitted document-editing operations.
- `VIEWER`: Can view the shared document and participant cursors, but cannot modify the shared document.

The exact privileges must be documented. In particular, decide whether the host is always allowed to edit, whether there can be only one host, and whether host transfer is supported. Do not silently add host transfer if it is not needed.

### Proposed implementation direction

1. Define a role enum in the shared session/client interface, for example `HOST`, `EDITOR`, and `VIEWER`.
2. Store the authoritative role in the Session Process's client record. Do not trust a role value supplied by a client as proof of permission.
3. Assign the initial session creator the HOST role.
4. Define the default role for newly joined clients and document the choice. A safe initial proposal is EDITOR only if that matches the intended session experience; otherwise require host approval or use VIEWER by default.
5. Add role information to client registration/session state and make it available to the UI.
6. Enforce permissions in the Session Process dispatcher, before any editing operation reaches the Editing Engine.
7. Reject INSERT, DELETE, REPLACE, and any other document-mutating request from VIEWER clients with a clear protocol error.
8. Ensure viewers cannot bypass the restriction by sending a manually constructed IPC message.
9. Add a host-only role-management command in Command mode, with a proposed syntax such as `:role <client_id> viewer` or `:role <client_id> editor`.
10. Parse and validate the command, check that the requester is the HOST, check that the target client exists, validate the requested role, and return a useful success or error message.
11. Broadcast role changes to affected clients so their UI can update immediately.
12. Display each participant's role in an appropriate participant/status view if the current TUI design supports it.
13. Make the client UI communicate read-only status clearly and prevent ordinary editing input where practical. This UI restriction is only a usability feature; server-side authorization remains authoritative.
14. Test unauthorized requests directly at the IPC/session boundary, not only through the visible UI.

### Required RBAC tests

- [ ] Session creator receives HOST role.
- [ ] Editor can insert, delete, and replace text.
- [ ] Viewer can receive and display document updates.
- [ ] Viewer cannot insert text.
- [ ] Viewer cannot delete text.
- [ ] Viewer cannot replace text.
- [ ] Viewer cannot bypass restrictions by sending direct IPC requests.
- [ ] Non-host cannot change participant roles.
- [ ] Host can promote a viewer to editor.
- [ ] Host can change an editor to viewer.
- [ ] Invalid client IDs are handled safely.
- [ ] Invalid role names are rejected.
- [ ] Disconnected clients are removed from role-management state.
- [ ] Role changes are reflected in the relevant client UI.
- [ ] Existing collaboration and synchronization continue to work after RBAC is enabled.

### Likely issues

- Role information differs between client and server.
- A client attempts to impersonate a higher-privilege role.
- The UI hides editing controls but the server still accepts unauthorized operations.
- Role changes race with an edit request already in progress.
- A host disconnects and the session has no documented host policy.
- Role commands contain invalid IDs or malformed arguments.

The roadmap must explain how to prevent and test these cases. The server must make the final authorization decision.

### Suggested priority

RBAC is a **Recommended feature candidate**. Evaluate it after the basic session lifecycle, client identity, IPC protocol, and centralized edit dispatch are working. It should be implemented before final collaborative integration testing if the team approves it. Do not begin RBAC before the session has a reliable way to identify connected clients.

---

## 11.2 Structure-Aware Synchronization: Research-Oriented Enhancement

### Motivation

In ordinary character-by-character collaborative synchronization, every intermediate keystroke can be propagated to other participants. While a developer is typing code, collaborators may temporarily see incomplete statements, unmatched brackets, unfinished expressions, or other syntactically invalid intermediate states.

For example, while a participant is typing a conditional statement, other participants may briefly see only an opening delimiter or an incomplete expression. These intermediate states are normal during editing, but they can make a shared code-editing session harder to follow.

A proposed enhancement is to investigate **Structure-Aware Synchronization**: use a parser or syntax representation to identify meaningful structural changes and decide how those changes are presented or propagated.

### Important distinction

This is a proposed enhancement, not a confirmed requirement of the existing Clementine architecture. The current project is a general collaborative terminal text editor. Structure-aware synchronization may move it toward a language-aware collaborative code editor.

The roadmap agent must not silently change the project's scope. First assess whether Clementine should remain a general text editor or deliberately become a collaborative code editor focused on one or more programming languages.

### Proposed research and implementation investigation

The roadmap should investigate the following possible stages:

1. Study the current synchronization path and establish exactly when and how edit operations are broadcast.
2. Define the user problem with reproducible examples of intermediate, incomplete code being shown to collaborators.
3. Decide whether the feature is intended to delay remote visibility, group edits into transactions, show pending edits separately, or synchronize syntax-tree-level changes. These are different designs and must not be treated as interchangeable.
4. Evaluate a parser-based approach for a clearly defined initial language, if language-specific parsing is approved.
5. Investigate Lossless Syntax Trees (LSTs), Stable Syntax Trees (SSTs), and other syntax representations only to the extent supported by reliable technical references and suitable libraries.
6. Evaluate how syntax nodes or structural edits could be mapped to the existing Rope and document-position model.
7. Define how whitespace, comments, formatting, and source text that is not represented as ordinary syntax nodes will be preserved.
8. Decide how incomplete or syntactically invalid local edits are represented. A parser may fail during normal typing; this must not make the editor unusable or cause a participant's work to disappear.
9. Define what collaborators see while a local edit is pending validation.
10. Define how accepted structural changes are ordered by the centralized Session Process.
11. Build a small isolated proof of concept before changing the main synchronization implementation.
12. Compare the proof of concept against ordinary text-operation synchronization using correctness, responsiveness, usability, and implementation complexity.

### Essential limitations and risks

Syntax-aware synchronization does not automatically solve concurrent semantic conflicts. If two developers edit the same function or overlapping syntax region, a parser or syntax tree alone does not determine how their intentions should be merged.

A separate conflict policy or concurrency-control mechanism may still be needed. Do not claim that this enhancement provides automatic conflict resolution unless such a mechanism is separately designed and tested.

Other risks include:

- Parser support may be language-specific.
- Incomplete code is common during typing, so syntax validation can fail frequently.
- Delaying updates may make collaboration feel less responsive.
- A syntax tree may not preserve every whitespace or comment detail unless a lossless representation is used.
- Mapping syntax changes to Rope offsets may be difficult, especially after earlier edits.
- Parser errors, large files, and frequent reparsing may affect performance.
- Different clients must agree on parser behavior and document versions.
- Structural synchronization may introduce new ordering and recovery problems.

### Required proof-of-concept tests, if approved

- [ ] Ordinary text editing remains available.
- [ ] Incomplete local code can still be typed without losing input.
- [ ] Collaborators receive updates according to the explicitly selected policy.
- [ ] Syntax-valid changes are handled correctly.
- [ ] Parser errors do not crash the client or session.
- [ ] Comments and whitespace are preserved.
- [ ] Multi-line edits are handled correctly.
- [ ] Edits to unrelated syntax regions do not corrupt one another.
- [ ] Concurrent edits to the same region are identified as a conflict or handled by a documented policy.
- [ ] Performance is measured against the baseline synchronization approach.
- [ ] The feature can be disabled or bypassed without breaking ordinary editing, if the architecture supports that design.

### Suggested priority

Structure-aware synchronization is an **Experimental/Optional research feature** unless the project owner explicitly promotes it to core scope. Do not place it ahead of the working Rope, modal editor, IPC protocol, centralized session, and reliable ordinary collaborative synchronization.

The roadmap must include a decision gate: first complete and measure baseline collaboration; then create a research/design task; then implement a small proof of concept only if time, parser choice, language scope, and integration risks are acceptable.

### Reference supplied by the project owner

The project owner supplied this research reference for investigation:

- ECOOP 2026 paper: https://drops.dagstuhl.de/storage/00lipics/lipics-vol372-ecoop2026/html/LIPIcs.ECOOP.2026.5/LIPIcs.ECOOP.2026.5.html

The roadmap agent must inspect the paper before making claims about its method, results, assumptions, or limitations. In particular, verify the supplied claim that semantic concurrency control and conflict resolution are outside its scope. Do not attribute capabilities to the paper without checking the source. Distinguish what the paper actually proposes from any design Clementine might independently adopt.

---

## 11.3 Feature Prioritization and Scope Control

The roadmap agent must create a feature-priority table with at least these columns:

- Feature.
- Classification: Core / Recommended / Experimental / Deferred.
- User problem addressed.
- Dependencies.
- Implementation complexity.
- Estimated effort.
- Risk.
- Earliest sensible implementation phase.
- Acceptance criteria.
- Decision required from project owner.

At minimum, classify the following:

1. Existing documented Clementine functionality as core scope, subject to repository audit.
2. Role-Based Access Control (HOST / EDITOR / VIEWER) as a recommended candidate.
3. Structure-Aware Synchronization as an experimental/research candidate.
4. Any additional feature ideas discovered by the agent as suggestions, not automatic requirements.

Do not add all suggested features to the critical path. Prioritize a stable, demonstrable implementation of the existing architecture over novelty. Explicitly show what should be postponed if the deadline becomes tight.

---

## 11.4 Mandatory Milestone: At Least 50% Verified Project Completion by January 5, 2027

The team has a hard interim target: **at least 50% of the project must be implemented and verified by January 5, 2027**.

Planning starts on December 21, 2026. Build a realistic schedule for the period:

- Start: December 21, 2026.
- Interim deadline: January 5, 2027.
- Target: At least 50% verified project completion.

The roadmap must not simply divide the number of checkboxes in half. Define a weighted completion model based on meaningful deliverables, complexity, dependencies, and demonstrated functionality.

### Requirements for the January 5 plan

1. Audit the actual repository first. Do not assume that all modules are unimplemented.
2. Identify the shortest technically valid path to a working prototype.
3. Prioritize foundational work that unlocks later modules.
4. Break the 15-day period into dated daily or multi-day work blocks.
5. For each work block, specify tasks, subtasks, dependencies, owner/agent role, deliverable, tests, and evidence required for completion.
6. Include time for debugging, integration, code review, and unexpected issues. Do not allocate every day exclusively to new feature development.
7. Identify tasks that can be performed in parallel only after their interfaces are agreed upon.
8. Identify tasks that must remain sequential.
9. Include a daily or milestone checkpoint to compare actual progress with the plan.
10. Include a recovery plan if the team falls behind.
11. Keep experimental Structure-Aware Synchronization out of the January 5 critical path unless the existing implementation is already substantially complete and the project owner explicitly approves it.
12. Consider implementing RBAC before January 5 only if the foundational client identity and dispatcher are ready and the core collaboration milestone remains on schedule. Otherwise schedule RBAC immediately after the baseline collaboration milestone.

### Suggested definition of 50% completion

Propose a weighted score that the team can understand and audit. A task should contribute to the score only when its acceptance criteria are met. For implementation tasks, generated code alone is not evidence of completion.

Use evidence such as:

- Successful build with documented commands.
- Passing automated tests.
- Demonstrated module behavior.
- Successful integration tests.
- Verified end-to-end workflow where applicable.
- Reviewed code and documented limitations.

Report both:

- **Implementation progress:** how much of the planned functionality has been implemented.
- **Verified progress:** how much has passed the required build, test, and integration checks.

The January 5 target is at least 50% verified progress, not merely 50% implementation progress.

### Minimum useful interim demonstration

The roadmap should aim to produce a demonstrable vertical slice by the interim deadline. Based on repository findings, evaluate whether this should include:

- A working Rust build and launch process.
- A usable terminal editor shell.
- Core Rope operations with tests.
- Basic modal editing.
- A defined IPC protocol and a working client/session connection.
- A minimal centralized session that can accept and process edits.

Do not promise that all these items can be completed in 15 days without inspecting the starting state. The agent must estimate feasibility, identify the actual 50% milestone, and state any scope trade-offs transparently.

---

## 11.5 Required Roadmap Updates for These Additions

When generating the roadmap, the agent must:

1. Integrate the RBAC candidate into the phase-by-phase plan at the correct dependency point.
2. Integrate Structure-Aware Synchronization as a research/design decision gate and optional proof of concept, not as an assumed core requirement.
3. Add implementation instructions, AI-agent task prompts, tests, acceptance criteria, and troubleshooting items for RBAC if approved.
4. Add research, feasibility, parser evaluation, Rope integration, and proof-of-concept tasks for Structure-Aware Synchronization if approved.
5. Update the architecture diagrams to show RBAC enforcement in the Session Process dispatcher. Show the optional syntax-aware path separately so it is not confused with the baseline architecture.
6. Update the module dependency diagram and integration sequence to include role metadata and authorization checks.
7. Add both features to the completion tracker with their correct priority and approval status.
8. Include the January 5, 2027 50%-verified-completion schedule and weighted progress calculation.
9. Keep the existing project requirements, AI-agent workflow, testing strategy, troubleshooting guidance, and final college demonstration checklist intact.
10. Clearly distinguish confirmed project requirements, proposed enhancements, open design decisions, and deferred ideas.

The roadmap must remain a practical implementation guide for beginner developers using AI coding agents. Its first action is still repository inspection and implementation-status verification; this document does not authorize the agent to start coding the application.
