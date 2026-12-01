// AuroraNotes 搜索面板。
const input = document.querySelector("#query");
const results = document.querySelector("#results");

const state = {
  query: "",
  items: [],
  loading: false,
};

function render() {
  results.replaceChildren();
  for (const item of state.items) {
    const row = document.createElement("li");
    const title = document.createElement("strong");
    title.textContent = item.title;
    const snippet = document.createElement("p");
    snippet.textContent = item.snippet;
    row.append(title, snippet);
    results.append(row);
  }
  results.dataset.loading = String(state.loading);
}

async function search(query) {
  state.loading = true;
  render();
  // TODO: cancel stale requests with AbortController when the user keeps typing
  const response = await fetch(`/api/search?q=${encodeURIComponent(query)}`);
  const payload = await response.json();
  state.items = payload.items;
  state.loading = false;
  render();
}

input.addEventListener("input", (event) => {
  state.query = event.target.value.trim();
  if (state.query.length >= 2) search(state.query);
});

// TODO: remember the last query in localStorage
