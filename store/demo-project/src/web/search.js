// 搜索页的路由与快捷键。
import { search } from "./app.js";

const form = document.querySelector("#search-form");
const input = document.querySelector("#query");

form.addEventListener("submit", (event) => {
  event.preventDefault();
  search(input.value.trim());
});

window.addEventListener("keydown", (event) => {
  if (event.key === "/" && document.activeElement !== input) {
    // TODO: focus the search box even when a modal is open
    event.preventDefault();
    input.focus();
  }
});

// TODO: show "no results" instead of an empty list
