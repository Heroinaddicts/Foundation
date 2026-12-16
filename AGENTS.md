# Foundation project rules

- Restrict reads, analysis, edits and generated artifacts to this Foundation directory and its descendants. Do not inspect parent or sibling project directories. Read attachments explicitly supplied by the user when needed.
- Do not use `std::unique_ptr`, `std::shared_ptr`, `std::weak_ptr`, `std::make_unique`, `std::make_shared`, or replacement automatic owning pointer wrappers in first-party project code. Leave bundled third-party libraries such as JsonCpp and Excel unchanged; their internal smart pointer use is outside this rule's scope.
- Manage allocation, ownership transfer and destruction explicitly. Preserve cleanup on failure and exception paths; owning classes must not permit accidental copying.
- Handle concurrency explicitly with documented thread ownership, lock boundaries and producer shutdown. Pointer ownership or reference counts do not establish thread safety. Never assume derived destruction is synchronized by a base destructor.

## Responsibility boundaries

- Keep Foundation focused on shared services and reusable game algorithms, including geometry and spatial indexing.
- Never select behavior by project, product identity, or higher-level architecture. Handle platform, hardware, and backend differences through common contracts and capability checks.
- Limit transport to connections and bytes, including framing and backpressure. Leave payload semantics and session orchestration to callers.
- Keep task scheduling, cancellation, and callback dispatch independent of caller workflows and business rules.
- Keep application policies and product-specific build dependencies out of Foundation. Existing exceptions set no precedent.
- Verify each new capability independently in Foundation without the originating project. Callers own business acceptance tests.
