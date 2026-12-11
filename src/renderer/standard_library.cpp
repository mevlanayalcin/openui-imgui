// openui_imgui — standard_library.cpp
// The exact 86-component OpenUI standard library (82 `openuiLibrary` components plus the
// four chat-only ones), kept prop-for-prop and bindable-for-bindable in sync with
// spec/standard_library_86.json. Also carries the prompt options the React library ships.
#include "openui_imgui/renderer.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace openui::imgui_ui {
namespace {

struct ComponentRow {
  const char* name;
  const char* group;
  const char* description;
  const char* props;     // comma separated, exact positional order
  const char* bindables; // comma separated
  int libraries;         // bit 1 = openuiLibrary, bit 2 = openuiChatLibrary
};

// Sorted by name, matching spec/standard_library_86.json.
const ComponentRow kComponents[] = {
  {"Accordion", "Layout", "Collapsible sections; each AccordionItem needs a value, trigger and content array.",
   "items", "", 3},
  {"AccordionItem", "Layout", "One collapsible section with a value id, a trigger label and content children.",
   "value,trigger,content", "", 3},
  {"AreaChart", "Charts (2D)", "Filled area under lines for cumulative totals and volume trends over time.",
   "labels,series,variant,xLabel,yLabel,height", "", 3},
  {"BarChart", "Charts (2D)", "Vertical bars for comparing values across categories, grouped or stacked.",
   "labels,series,variant,xLabel,yLabel,height", "", 3},
  {"BoldText", "Cards", "Emphasised inline value with an optional subtext line.",
   "variant,value,subtext,subtextVariant,size", "", 3},
  {"Button", "Buttons", "Action button: label plus an action plan, primary/secondary/tertiary variants.",
   "label,action,variant,type,size", "", 3},
  {"Buttons", "Buttons", "A row or column of buttons.",
   "buttons,direction", "", 3},
  {"Callout", "Content", "Inline status banner (info, success, warning, error, neutral) with a dismissible visible flag.",
   "variant,title,description,visible", "visible", 3},
  {"Card", "Content", "Surface container that stacks its children vertically.",
   "children,sources", "", 3},
  {"CardHeader", "Content", "Page-level heading with an optional subtitle.",
   "title,subtitle", "", 3},
  {"Carousel", "Layout", "Horizontal, paged strip of slides; each slide is an array of children.",
   "children,variant", "", 3},
  {"CheckBoxGroup", "Forms", "Group of checkboxes bound to a value record.",
   "name,items,rules,value", "value", 3},
  {"CheckBoxItem", "Forms", "One checkbox option inside a CheckBoxGroup.",
   "name,items,rules,value", "value", 3},
  {"ChipItem", "Forms", "Selectable chip option with a value, label and optional icon.",
   "value,label,icon,disabled", "", 3},
  {"Chips", "Forms", "Compact single or multiple selection pills.",
   "name,type,items,rules,defaultValue", "", 3},
  {"CodeBlock", "Content", "Syntax-highlighted code surface with a language badge and copy button.",
   "language,codeString", "", 3},
  {"Col", "Tables", "A table column: header label, its data array, and an optional display type.",
   "label,data,type", "", 3},
  {"CompositeCardBlock", "Cards", "Rich product or offer cards with a header, body stack and footer button.",
   "items,layout,responsive,action,gap", "", 3},
  {"CompositeCardItem", "Cards", "One composite card: optional header, body elements and a price/button footer.",
   "id,header,body,footer", "", 3},
  {"ContextCardBlock", "Cards", "Medium summary cards with a title, markdown body and optional background image.",
   "items,layout,responsive,action,gap", "", 3},
  {"ContextCardItem", "Cards", "One context card: title (text or Tag), body, and optional gray tint or background image.",
   "id,title,body,bgColor,bgImageSrc,bgImageAlt", "", 3},
  {"DatePicker", "Forms", "Calendar date field, single or range mode, bound to reactive value.",
   "name,mode,rules,value", "value", 3},
  {"EditableTable", "Tables", "Table whose cells can be edited inline and submitted as form data.",
   "name,columns,data", "", 3},
  {"EntityList", "Data Display", "Compact two-column key/value rows with optional header and footer.",
   "rows,size,header,footer", "", 3},
  {"FollowUpBlock", "Chat", "Clickable follow-up suggestions placed at the end of a response.",
   "items", "", 2},
  {"FollowUpItem", "Chat", "One follow-up suggestion that is sent as the next user message.",
   "text", "", 2},
  {"Form", "Forms", "Form container with named fields, submit buttons and validation.",
   "name,buttons,fields", "", 3},
  {"FormControl", "Forms", "Form field wrapper: label, input widget and an optional hint.",
   "label,input,hint", "", 3},
  {"HorizontalBarChart", "Charts (2D)", "Horizontal bars; best when category labels are long or ranked.",
   "labels,series,variant,xLabel,yLabel", "", 3},
  {"Icon", "Data Display", "A lucide icon by kebab-case name, with a category fallback.",
   "name,category", "", 3},
  {"IconButton", "Buttons", "Icon-only button with an action, variant, size and square/circle shape.",
   "name,icon,action,variant,size,shape", "", 3},
  {"IconText", "Cards", "Icon paired with a title and optional subtitle.",
   "icon,iconVariant,iconSize,title,subtitle,bold,layout", "", 3},
  {"Image", "Content", "Inline image with alt text (alt comes before src).",
   "alt,src", "", 3},
  {"ImageBlock", "Content", "Full-width image block (src comes before alt).",
   "src,alt", "", 3},
  {"ImageGallery", "Content", "Grid or strip of images with optional captions.",
   "images", "", 3},
  {"ImageText", "Cards", "Image with title and subtitle in a horizontal or vertical layout.",
   "src,alt,title,subtitle,bold,layout,imageSize", "", 3},
  {"ImageTextLarge", "Cards", "Large image with a title and subtitle.",
   "src,alt,title,subtitle,bold", "", 3},
  {"InlineHeader", "Content", "Compact heading plus description for labelling a block.",
   "heading,description", "", 3},
  {"Input", "Forms", "Single-line text field supporting text, email, password, number and url.",
   "name,placeholder,type,rules,value", "value", 3},
  {"Label", "Forms", "Small field label.",
   "text", "", 3},
  {"LineChart", "Charts (2D)", "Lines over categories for trends and continuous data.",
   "labels,series,variant,xLabel,yLabel,height", "", 3},
  {"ListBlock", "Data Display", "Numbered or image list of ListItems with optional per-item actions.",
   "items,variant,size", "", 3},
  {"ListItem", "Data Display", "List row with title, optional subtitle, image and action.",
   "title,subtitle,image,actionLabel,action", "", 3},
  {"MarkDownRenderer", "Content", "Markdown block: headings, emphasis, inline code, lists, quotes and links.",
   "textMarkdown,variant", "", 3},
  {"MetricIndicatorInline", "Cards", "Metric value with an optional trend indicator.",
   "value,subtext,trend", "", 3},
  {"MetricIndicatorWithStrikethrough", "Cards", "Metric value with a struck-through previous value and trend.",
   "value,subtext,previousValue,trend", "", 3},
  {"Modal", "Layout", "Dialog bound to a boolean reactive open flag.",
   "title,open,children,size", "open", 1},
  {"OptionCard", "Forms", "Large selectable card with a title, subtitle and optional icon or image.",
   "value,title,subtitle,topContent,disabled", "", 3},
  {"OptionCards", "Forms", "Group of option cards for single or multiple selection.",
   "name,type,items,rules,defaultValue", "", 3},
  {"OverviewCardBlock", "Cards", "KPI cards: an icon/text top line with a metric underneath.",
   "items,layout,responsive,action,gap", "", 3},
  {"OverviewCardItem", "Cards", "One KPI card: top content and an optional metric.",
   "id,top,bottom", "", 3},
  {"PieChart", "Charts (1D)", "Circular slices from plucked label and value arrays; pie or donut.",
   "labels,values,variant,appearance", "", 3},
  {"Point", "Charts (Scatter)", "One scatter point with x, y and optional z.",
   "x,y,z", "", 3},
  {"RadarChart", "Charts (2D)", "Multi-series spider chart across labelled axes.",
   "labels,series", "", 3},
  {"RadialChart", "Charts (1D)", "Radial progress rings for part-to-whole values.",
   "labels,values", "", 3},
  {"RadioGroup", "Forms", "Single-choice radio group bound to a value.",
   "name,items,defaultValue,rules,value", "value", 3},
  {"RadioItem", "Forms", "One radio option with a label, description and value.",
   "label,description,value", "", 3},
  {"ScatterChart", "Charts (Scatter)", "Scatter plot from named datasets of points.",
   "datasets,xLabel,yLabel", "", 3},
  {"ScatterSeries", "Charts (Scatter)", "A named point set inside a ScatterChart.",
   "name,points", "", 3},
  {"SectionBlock", "Layout", "Collapsible sections that auto-open as they stream in.",
   "sections,isFoldable", "", 2},
  {"SectionItem", "Layout", "One section: value id, trigger label and content array.",
   "value,trigger,content", "", 2},
  {"Select", "Forms", "Dropdown select bound to a string value.",
   "name,items,placeholder,rules,value,size", "value", 3},
  {"SelectItem", "Forms", "One select option.",
   "name,items,placeholder,rules,value,size", "value", 3},
  {"Separator", "Layout", "Horizontal or vertical divider.",
   "orientation,decorative", "", 3},
  {"Series", "Charts (2D)", "A named data series for bar, line, area and radar charts.",
   "category,values", "", 3},
  {"SingleStackedBarChart", "Charts (1D)", "One bar split into proportional segments.",
   "labels,values", "", 3},
  {"Slice", "Charts (1D)", "A named slice value used by one-dimensional charts.",
   "category,value", "", 3},
  {"Slider", "Forms", "Continuous or discrete slider bound to an array of numbers.",
   "name,variant,min,max,step,defaultValue,label,rules,value", "value", 3},
  {"SnippetCardBlock", "Cards", "Compact key/value cards for facts and KPIs.",
   "items,layout,responsive,action,gap", "", 3},
  {"SnippetCardItem", "Cards", "Small card with a left label and a right value.",
   "id,lhs,rhs", "", 3},
  {"Stack", "Layout", "Vertical (column) or horizontal (row) flex container with gap, align, justify and wrap.",
   "children,direction,gap,align,justify,wrap", "", 1},
  {"Steps", "Layout", "Connected timeline of ordered steps.",
   "items", "", 3},
  {"StepsItem", "Layout", "One step with a title and details.",
   "title,details", "", 3},
  {"SwitchGroup", "Forms", "Group of toggle switches bound to a boolean record.",
   "name,items,variant,value", "value", 3},
  {"SwitchItem", "Forms", "One toggle switch option.",
   "name,items,variant,value", "value", 3},
  {"TabItem", "Layout", "One tab: value id, trigger label and content array.",
   "value,trigger,content", "", 3},
  {"Table", "Tables", "Column-oriented data table: one Col per column with its own data array.",
   "columns", "", 3},
  {"Tabs", "Layout", "Tabbed container of TabItems.",
   "items", "", 3},
  {"Tag", "Data Display", "Small status pill with a semantic variant and optional icon.",
   "text,icon,size,variant", "", 3},
  {"TagBlock", "Data Display", "Row of plain-text tags.",
   "tags,size", "", 3},
  {"Text", "Cards", "Inline text value with an optional subtext line.",
   "variant,value,subtext,subtextVariant,size", "", 3},
  {"TextArea", "Forms", "Multi-line text field.",
   "name,placeholder,rows,rules,value", "value", 3},
  {"TextCallout", "Content", "Inline callout with a title and description.",
   "variant,title,description", "", 3},
  {"TextContent", "Content", "Body text block with small/default/large weights.",
   "text,size", "", 3},
  {"VisualCardBlock", "Cards", "Image-first cards with bold body text and an optional tag.",
   "items,layout,responsive,action,gap", "", 3},
  {"VisualCardItem", "Cards", "One visual card: background image, bold body and tag.",
   "body,id,bgImageSrc,tag,bgImageAlt", "", 3},
};

constexpr size_t kComponentCount = sizeof(kComponents) / sizeof(kComponents[0]);

std::vector<std::string> splitList(const char* text) {
  std::vector<std::string> out;
  std::string current;
  for (const char* p = text; p && *p; ++p) {
    if (*p == ',') {
      if (!current.empty()) out.push_back(current);
      current.clear();
      continue;
    }
    if (*p != ' ') current.push_back(*p);
  }
  if (!current.empty()) out.push_back(current);
  return out;
}

bool contains(const std::vector<std::string>& list, const std::string& value) {
  return std::find(list.begin(), list.end(), value) != list.end();
}

Value stringArray(const std::vector<std::string>& items) {
  std::vector<Value> out;
  out.reserve(items.size());
  for (const auto& item : items) out.push_back(Value::string(item));
  return Value::array(std::move(out));
}

std::string signatureFor(const std::vector<std::string>& props,
                         const std::vector<std::string>& bindables) {
  std::string signature;
  for (size_t i = 0; i < props.size(); i++) {
    if (i) signature += ", ";
    signature += props[i];
    if (contains(bindables, props[i])) signature += ": $binding";
  }
  return signature;
}

// Builds the standard-form library document, loads it, then enriches the component
// signatures, descriptions and component groups used by generateSystemPrompt().
openui::LibrarySpec buildLibrary(const char* root, int libraryBit) {
  std::vector<std::pair<std::string, Value>> componentEntries;
  for (size_t i = 0; i < kComponentCount; i++) {
    const ComponentRow& row = kComponents[i];
    if ((row.libraries & libraryBit) == 0) continue;
    const std::vector<std::string> props = splitList(row.props);
    const std::vector<std::string> bindables = splitList(row.bindables);
    Value definition = Value::object({{"props", stringArray(props)}});
    if (!bindables.empty()) definition.set("bindable", stringArray(bindables));
    componentEntries.emplace_back(row.name, std::move(definition));
  }

  Value document = Value::object({
      {"root", Value::string(root)},
      {"components", Value::object(std::move(componentEntries))},
  });

  openui::LibrarySpec spec = openui::LibrarySpec::load(openui::jsonSerialize(document));

  // Signatures + descriptions, in the reference order.
  for (const auto& kv : spec.components.items) {
    for (size_t i = 0; i < kComponentCount; i++) {
      if (kv.first != kComponents[i].name) continue;
      const std::vector<std::string> props = splitList(kComponents[i].props);
      const std::vector<std::string> bindables = splitList(kComponents[i].bindables);
      auto* entry = spec.components.find(kv.first);
      if (entry) *entry = {signatureFor(props, bindables), kComponents[i].description};
      break;
    }
  }

  // Component groups mirroring openuiComponentGroups.
  static const char* const layoutNotes[] = {
      "For grid-like layouts use Stack with direction \"row\" and wrap set to true.",
      "Use Tabs for alternative views and Accordion for supplementary content.",
      "Modal is bound to a reactive boolean: Modal(\"Title\", $showModal, [content]).",
  };
  static const char* const tableNotes[] = {
      "Table is column-oriented: Table([Col(\"Label\", labels), Col(\"Value\", values, \"number\")]).",
      "Prefer Table for read-only data; use EditableTable only when editing is requested.",
  };
  static const char* const formNotes[] = {
      "Define each FormControl as its own reference so fields stream progressively.",
      "rules is an optional object: { required: true, email: true, minLength: 8 }.",
      "Form always takes Buttons(...) as its second argument.",
  };
  static const char* const chartNotes[] = {
      "Charts take column arrays: LineChart(labels, [Series(\"Name\", values)]).",
      "Use \"natural\" for smooth trends, \"linear\" for precise point-to-point data.",
      "For large values scale the data and put the unit in the axis label.",
  };
  static const char* const cardNotes[] = {
      "SnippetCardItem: lhs (IconText | ImageText) and rhs (Text | BoldText).",
      "OverviewCardItem: top (IconText | ImageText | Text) and bottom MetricIndicatorInline.",
      "CompositeCardItem: header, body elements, and footer with price and Button.",
      "Text, BoldText, IconText and MetricIndicator are inline building blocks inside cards.",
  };
  static const char* const dataNotes[] = {
      "EntityList is a compact two-column key/value list; size \"small\" has no header/footer.",
      "Tag variant must be semantically correct: success, danger, warning, info or neutral.",
  };
  struct GroupRow {
    const char* name;
    const char* const* notes;
    size_t noteCount;
  };
  const GroupRow groups[] = {
      {"Layout", layoutNotes, 3},
      {"Tables", tableNotes, 2},
      {"Forms", formNotes, 3},
      {"Charts (2D)", chartNotes, 3},
      {"Charts (1D)", chartNotes, 3},
      {"Charts (Scatter)", chartNotes, 3},
      {"Cards", cardNotes, 4},
      {"Data Display", dataNotes, 2},
  };

  for (const auto& group : groups) {
    std::vector<std::string> names;
    for (size_t i = 0; i < kComponentCount; i++) {
      const ComponentRow& row = kComponents[i];
      if ((row.libraries & libraryBit) == 0) continue;
      if (group.name != row.group) continue;
      names.emplace_back(row.name);
    }
    if (names.empty()) continue;
    std::vector<std::string> notes;
    for (size_t i = 0; i < group.noteCount; i++) notes.emplace_back(group.notes[i]);
    spec.componentGroups.emplace_back(group.name, std::move(names), std::move(notes));
  }

  // Whatever is left (Content, Buttons, Chat) keeps declaration order.
  std::vector<std::string> grouped;
  for (const auto& group : spec.componentGroups)
    for (const auto& name : std::get<1>(group)) grouped.push_back(name);
  std::vector<std::string> remaining;
  for (const auto& kv : spec.components.items)
    if (!contains(grouped, kv.first)) remaining.push_back(kv.first);
  if (!remaining.empty()) {
    std::vector<std::string> notes{
        "Use Card to group related KPIs or sections; Stack with direction \"row\" for side by side layouts.",
        "Icon renders a lucide icon by kebab-case name and falls back to its category.",
    };
    spec.componentGroups.emplace_back("Content", std::move(remaining), std::move(notes));
  }
  return spec;
}

} // namespace

openui::LibrarySpec standardLibrary() { return buildLibrary("Stack", 1); }

openui::LibrarySpec chatLibrary() { return buildLibrary("Card", 2); }

openui::LibrarySpec fullStandardLibrary() { return buildLibrary("Stack", 1 | 2); }

openui::PromptOptions standardPromptOptions() {
  openui::PromptOptions options;
  options.bindings = true;
  options.builtinFunctions = true;
  options.toolCalls = false;
  // Mirrors openuiExamples in the React library (prompt-options/index.ts). Keeping the
  // examples byte-for-byte identical means the prompt golden tests converge on both hosts.
  options.examples = R"OUI(Example 1 — Table (column-oriented):

root = Stack([title, tbl])
title = TextContent("Top Languages", "large-heavy")
tbl = Table([Col("Language", langs), Col("Users (M)", users), Col("Year", years)])
langs = ["Python", "JavaScript", "Java", "TypeScript", "Go"]
users = [15.7, 14.2, 12.1, 8.5, 5.2]
years = [1991, 1995, 1995, 2012, 2009]

Example 2 — Bar chart:

root = Stack([title, chart])
title = TextContent("Q4 Revenue", "large-heavy")
chart = BarChart(labels, [s1, s2], "grouped")
labels = ["Oct", "Nov", "Dec"]
s1 = Series("Product A", [120, 150, 180])
s2 = Series("Product B", [90, 110, 140])

Example 3 — Form with validation:

root = Stack([title, form])
title = TextContent("Contact Us", "large-heavy")
form = Form("contact", btns, [nameField, emailField, countryField, msgField])
nameField = FormControl("Name", Input("name", "Your name", "text", { required: true, minLength: 2 }))
emailField = FormControl("Email", Input("email", "you@example.com", "email", { required: true, email: true }))
countryField = FormControl("Country", Select("country", countryOpts, "Select...", { required: true }))
msgField = FormControl("Message", TextArea("message", "Tell us more...", 4, { required: true, minLength: 10 }))
countryOpts = [SelectItem("us", "United States"), SelectItem("uk", "United Kingdom"), SelectItem("de", "Germany")]
btns = Buttons([Button("Submit", @ToAssistant("Submit"), "primary"), Button("Cancel", @ToAssistant("Cancel"), "secondary")])

Example 4 — Tabs with mixed content:

root = Stack([title, tabs])
title = TextContent("React vs Vue", "large-heavy")
tabs = Tabs([tabReact, tabVue])
tabReact = TabItem("react", "React", reactContent)
tabVue = TabItem("vue", "Vue", vueContent)
reactContent = [TextContent("React is a library by Meta for building UIs."), Callout("info", "Note", "React uses JSX syntax.")]
vueContent = [TextContent("Vue is a progressive framework by Evan You."), Callout("success", "Tip", "Vue has a gentle learning curve.")]

Example 5 — KPI and product cards:

root = Stack([kpiHeader, kpiBlock, productsHeader, productCards])
kpiHeader = InlineHeader("This Month", "Key account metrics")
kpiBlock = SnippetCardBlock([kpi1, kpi2, kpi3])
kpi1 = SnippetCardItem("revenue", kpi1lhs, kpi1rhs)
kpi1lhs = IconText(kpi1icon, "neutral", "m", "Revenue", "Month to date", false, "horizontal")
kpi1icon = Icon("circle-dollar-sign", "finance")
kpi1rhs = BoldText("number", "$48,200", "+8.1%", "metric")
kpi2 = SnippetCardItem("active-users", kpi2lhs, kpi2rhs)
kpi2lhs = IconText(kpi2icon, "neutral", "m", "Active Users", "This month", false, "horizontal")
kpi2icon = Icon("users", "people")
kpi2rhs = BoldText("number", "1,204", "+3.4%", "metric")
kpi3 = SnippetCardItem("churn", kpi3lhs, kpi3rhs)
kpi3lhs = IconText(kpi3icon, "neutral", "m", "Churn", "This month", false, "horizontal")
kpi3icon = Icon("user-minus", "people")
kpi3rhs = BoldText("number", "1.8%", "-0.3%", "metric")
productsHeader = InlineHeader("Top Products", "By units sold")
productCards = CompositeCardBlock([p1, p2])
p1 = CompositeCardItem("widget-pro", p1header, [p1body], p1footer)
p1header = IconText(p1icon, "neutral", "m", "Widget Pro", "Best seller", true, "horizontal")
p1icon = Icon("package", "shopping")
p1body = MetricIndicatorInline("2,410 units", "Sold this month", { direction: "up", value: 12 })
p1footer = { price: BoldText("text", "$29.00"), button: p1btn }
p1btn = Button("View Details", @ToAssistant("Show details for Widget Pro"), "secondary")
p2 = CompositeCardItem("widget-mini", p2header, [p2body], p2footer)
p2header = IconText(p2icon, "neutral", "m", "Widget Mini", "New arrival", true, "horizontal")
p2icon = Icon("box", "shopping")
p2body = MetricIndicatorInline("980 units", "Sold this month", { direction: "up", value: 4 })
p2footer = { price: BoldText("text", "$14.00"), button: p2btn }
p2btn = Button("View Details", @ToAssistant("Show details for Widget Mini"), "secondary")

Example 6 — Editable table and a selection form:

root = Stack([tableHeader, editTable, formHeader, prefsForm])
tableHeader = InlineHeader("Team Roster", "Click a cell to edit")
editTable = EditableTable("roster", [colName, colRole, colStart], [row1, row2])
colName = { type: "text", key: "name", header: "Name" }
colRole = { type: "select", key: "role", header: "Role", options: [roleEng, roleDesign] }
roleEng = { value: "eng", label: "Engineering" }
roleDesign = { value: "design", label: "Design" }
colStart = { type: "date-single", key: "start", header: "Start Date" }
row1 = { id: "1", values: ["Alex Kim", "eng", "2024-01-15"] }
row2 = { id: "2", values: ["Jamie Lee", "design", "2024-03-02"] }
formHeader = InlineHeader("Preferences", "Tell us how you like to work")
prefsForm = Form("prefs", formButtons, [fc1, fc2])
fc1 = FormControl("Working Style", styleCards, "Pick the one that fits best")
styleCards = OptionCards("style", "single", [style1, style2])
style1 = OptionCard("focused", "Deep Focus", "Long uninterrupted blocks", style1icon)
style1icon = Icon("target", "tools")
style2 = OptionCard("collab", "Collaborative", "Frequent pairing and syncs", style2icon)
style2icon = Icon("users", "people")
fc2 = FormControl("Tools", toolChips, "Select all that apply")
toolChips = Chips("tools", "multiple", [tool1, tool2, tool3])
tool1 = ChipItem("figma", "Figma", tool1icon)
tool1icon = Icon("figma", "design")
tool2 = ChipItem("slack", "Slack", tool2icon)
tool2icon = Icon("message-square", "communication")
tool3 = ChipItem("notion", "Notion", tool3icon)
tool3icon = Icon("notebook", "text")
formButtons = Buttons([Button("Save", @ToAssistant("Save preferences"), "primary")])OUI";

  // Mirrors openuiAdditionalRules in the React library, in declaration order.
  options.additionalRules = {
      "When asked about data, generate realistic/plausible data",
      "For grid-like layouts, use Stack with direction \"row\" and wrap=true. Avoid justify=\"between\" unless you specifically want large gutters.",
      "For forms, define one FormControl reference per field so controls can stream progressively.",
      "For forms, always provide the second Form argument with Buttons(...) actions: Form(name, buttons, fields).",
      "Never nest Form inside Form.",
      "Use @Reset($var1, $var2) after form submit to restore defaults — not @Set($var, \"\")",
      "Multi-query refresh: Action([@Run(mutation), @Run(query1), @Run(query2), @Reset(...)])",
      "$variables are reactive: changing via Select or @Set re-evaluates all Queries and expressions referencing them",
      "Use existing components (Tabs, Accordion, Modal) before inventing ternary show/hide patterns",
      "Card blocks (SnippetCardBlock, OverviewCardBlock, ContextCardBlock, CompositeCardBlock, VisualCardBlock) need at least 2 items; every item in a block must have the same structure.",
      "Text / BoldText / IconText / ImageText / ImageTextLarge / MetricIndicatorInline / MetricIndicatorWithStrikethrough are inline building blocks used INSIDE card items — do not place them directly in a Stack or Card.",
      "EntityList size='small' (no header/footer) is only for use inside a CompositeCardItem body; use size='default' everywhere else.",
      "Image URLs must be real (from a tool result or the user) — never invent or template an image URL.",
      "Always pass a category to Icon — it enables a topical fallback when the exact icon name is unavailable.",
      "EditableTable requires the consuming app to persist edits — use it only when the user or app explicitly asks for an editable table; default to Table for read-only data.",
  };
  return options;
}

} // namespace openui::imgui_ui
