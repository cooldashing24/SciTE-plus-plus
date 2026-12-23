import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import App from "./App";
import TabSizeDialog from "./TabSizeDialog";
import "./styles.css";

const params = new URLSearchParams(window.location.search);
const isTabSizeDialog = params.get("dialog") === "tabsize";

createRoot(document.getElementById("root")!).render(
  <StrictMode>{isTabSizeDialog ? <TabSizeDialog /> : <App />}</StrictMode>
);
