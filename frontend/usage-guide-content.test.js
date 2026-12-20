// Headless check that usage-guide-content.js parses and holds the guide.
// A Markdown `code` span inside its template literal must be written \`...\`
// -- two unescaped backticks once ended the string early and the in-app
// Usage Guide stayed blank for two months (fixed 2026-12-20).
// @jstest-prelude: usage-guide-content.js

(function () {
  const text = typeof USAGE_GUIDE_MARKDOWN === "string" ? USAGE_GUIDE_MARKDOWN : "";
  const problems = [];
  if (text.length < 1000) problems.push(`guide text missing or short (${text.length} chars)`);
  for (const heading of ["Internals", "SET BREAK", "Sample banks (UUID)"]) {
    if (!text.includes(heading)) problems.push(`guide does not mention "${heading}"`);
  }
  console.log(problems.length ? `FAIL: ${problems.join("; ")}` : "PASS: the guide parses and has its sections");
})();
