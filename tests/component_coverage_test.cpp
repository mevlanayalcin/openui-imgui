// openui_imgui — component coverage test
// 1. The native library matches spec/standard_library_86.json prop-for-prop.
// 2. Every standard component has a registered renderer.
// 3. A program using all 86 components parses without errors, resolves every name, paints
//    real draw data in a headless ImGui + ImPlot frame, and renders zero "unsupported".
// 4. Actions (@Set, @Reset, @ToAssistant, @OpenUrl), two-way bindings and form validation
//    work through the renderer's interaction API.
#include <imgui.h>
#include <implot.h>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "openui_imgui/icons.hpp"
#include "openui_imgui/renderer.hpp"
#include "openui_imgui/theme.hpp"
#include "openui_lang/evaluator.hpp"

using json = nlohmann::ordered_json;
using namespace openui;
using namespace openui::imgui_ui;

namespace {

int gChecks = 0;
int gFailures = 0;

void expect(bool condition, const std::string& message) {
  gChecks++;
  if (condition) return;
  gFailures++;
  std::printf("  FAIL  %s\n", message.c_str());
}

void section(const char* name) { std::printf("\n[%s]\n", name); }

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("cannot read " + path);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

std::string standardLibraryPath(int argc, char** argv) {
  if (argc > 1) return argv[1];
  return OPENUI_STANDARD_LIBRARY_JSON;
}

// Headless ImGui + ImPlot context: no window, no GPU, software font atlas.
struct HeadlessContext {
  HeadlessContext() {
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0f, 900.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    loadFonts();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    applyTheme(ThemeMode::Dark);
  }
  ~HeadlessContext() {
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
  }
};

int frame(ImGuiRenderer& renderer, float height = 2600.0f) {
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1240.0f, height + 40.0f);
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(1240.0f, height));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 16.0f));
  ImGui::Begin("OpenUI", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar();
  renderer.render();
  ImGui::End();
  ImGui::Render();
  return ImGui::GetDrawData()->TotalVtxCount;
}

void collectTypes(const Value& value, std::set<std::string>& types) {
  if (value.isNull() || value.isInvalid()) return;
  if (value.tag() == Value::Tag::Array) {
    for (const auto& item : value.asArray()) collectTypes(item, types);
    return;
  }
  if (value.tag() != Value::Tag::Element) return;
  auto element = value.asElement();
  if (!element) return;
  types.insert(element->typeName);
  for (const auto& prop : element->props) collectTypes(prop.second, types);
}

std::string joinMissing(const std::set<std::string>& all, const std::set<std::string>& have) {
  std::string out;
  for (const auto& name : all) {
    if (have.count(name)) continue;
    if (!out.empty()) out += ", ";
    out += name;
  }
  return out;
}

// ─── The full-coverage program ──────────────────────────────────────────────

const char* kCoverageProgram = R"OUI(
$query = "hello"
$showModal = false
$showCallout = true
$count = 0
$date = "2026-01-15"
$slider = [40]
$cb = { "news": true, "offers": false }
$radio = "one"
$sw = { "email": true, "push": false }

root = Stack(page, "column", "l", "stretch", "start", false)

page = [headerIntro, cardSample, textRow, tagRow, calloutBlock, tabsBlock, accordionBlock, sectionBlock, stepsBlock, carouselBlock, sep1, modalBlock, snippetBlock, overviewBlock, contextBlock, compositeBlock, visualBlock, chartsRow1, chartsRow2, chartsRow3, chartsRow4, tableBlock, editableBlock, entityBlock, listBlock, formBlock, imageRow, imageBlockWidget, imageTextRow, codeBlock, markdownBlock, followUp, nestedStack, actionRow]

headerIntro = InlineHeader("Component gallery", "Every standard OpenUI component rendered natively")
cardSample = Card([cardHeader, cardBodyText, sourceTag], sourcesList)
sourcesList = [{ title: "OpenUI documentation", url: "https://www.openui.com/docs", sourceName: "OpenUI" }]
cardHeader = CardHeader("Quarterly review", "Revenue, costs and pipeline at a glance")
cardBodyText = TextContent("All numbers are synthetic and generated for the renderer test.", "small")
sourceTag = Tag("verified", tagCheckIcon, "sm", "success")
tagCheckIcon = Icon("circle-check", "status")

textRow = Stack([textWidget, boldWidget, labelWidget, metricInlineWidget, metricStrikeWidget, textContentBlock], "row", "m", "stretch", "start", true)
textWidget = Text("text", "Revenue", "+8.2%", "metric", "md")
boldWidget = BoldText("number", "$1,204", "+3.4%", "metric", "md")
labelWidget = Label("Account")
metricInlineWidget = MetricIndicatorInline("$48,200", "MRR", trendUp)
metricStrikeWidget = MetricIndicatorWithStrikethrough("$52,000", "ARR", "$48,000", trendUp)
trendUp = { direction: "up", value: 8.1 }
textContentBlock = TextContent("Body copy with a slightly longer sentence so wrapping is exercised properly.", "default")

tagRow = Stack([tagWidget, tagBlock, iconWidget, iconButtonWidget, iconTextWidget], "row", "m", "stretch", "start", true)
tagWidget = Tag("Live", null, "sm", "info")
tagBlock = TagBlock(["alpha", "beta", "gamma"], "sm")
iconWidget = Icon("circle-dollar-sign", "finance")
iconButtonWidget = IconButton("Refresh", refreshIcon, null, "secondary", "small", "circle")
refreshIcon = Icon("refresh", "actions")
iconTextWidget = IconText(boltIcon, "info", "m", "Fast", "Sub-second streaming", true, "horizontal")
boltIcon = Icon("zap", "energy")

calloutBlock = Stack([calloutInfo, textCallout, calloutSuccess], "column", "s")
calloutInfo = Callout("info", "Heads up", "Callouts surface notable status without breaking the flow.", $showCallout)
textCallout = TextCallout("warning", "Check the numbers", "Text callouts are a lighter, inline variant.")
calloutSuccess = Callout("success", "Saved", "Your changes are live.", null)

tabsBlock = Tabs([tab1, tab2])
tab1 = TabItem("overview", "Overview", [textContentBlock])
tab2 = TabItem("detail", "Detail", [cardBodyText])

accordionBlock = Accordion([acc1, acc2])
acc1 = AccordionItem("one", "How do bindings work?", [textContentBlock])
acc2 = AccordionItem("two", "What about validation?", [cardBodyText])

sectionBlock = SectionBlock([section1, section2], true)
section1 = SectionItem("s1", "Summary", [textContentBlock])
section2 = SectionItem("s2", "Details", [cardBodyText])

stepsBlock = Steps([step1, step2, step3])
step1 = StepsItem("Scope", "Collect the components and their props.")
step2 = StepsItem("Render", "Stream the tree into ImGui.")
step3 = StepsItem("Verify", "Run the conformance and coverage suites.")

carouselBlock = Carousel([slide1, slide2], "card")
slide1 = [textContentBlock, tagWidget]
slide2 = [cardBodyText, tagBlock]

sep1 = Separator("horizontal", false)

modalBlock = Modal("Reactive dialog", $showModal, [modalBody, modalButton], "md")
modalBody = TextContent("Modals bind to a reactive boolean.", "default")
modalButton = Button("Close", Action([@Set($showModal, false)]), "secondary")

snippetBlock = SnippetCardBlock([snippet1, snippet2], "grid", true, null, 12)
snippet1 = SnippetCardItem("s1", iconTextWidget, boldWidget)
snippet2 = SnippetCardItem("s2", iconTextWidget, metricInlineWidget)

overviewBlock = OverviewCardBlock([overview1, overview2], "grid", true)
overview1 = OverviewCardItem("o1", iconTextWidget, metricInlineWidget)
overview2 = OverviewCardItem("o2", iconTextWidget, metricStrikeWidget)

contextBlock = ContextCardBlock([context1, context2], "grid", true)
context1 = ContextCardItem("c1", "Region", "Northern Europe is growing fastest.", null, null, null)
context2 = ContextCardItem("c2", "Segment", "Enterprise expansion drives the quarter.", "gray", null, null)

compositeBlock = CompositeCardBlock([composite1, composite2], "grid", true, null, 12)
composite1 = CompositeCardItem("p1", iconTextWidget, [boldWidget, tagBlock], compositeFooter)
composite2 = CompositeCardItem("p2", iconTextWidget, [cardBodyText], null)
compositeFooter = { price: BoldText("number", "$99", null, "text", "md"), button: buyButton }
buyButton = Button("Buy", @ToAssistant("Buy plan"), "primary")

visualBlock = VisualCardBlock([visual1, visual2], "carousel", true)
visual1 = VisualCardItem(boldWidget, "v1", "https://example.com/one.png", tagWidget, "Mountain")
visual2 = VisualCardItem(boldWidget, "v2", null, tagWidget, "Desert")

labelsQ = ["Q1", "Q2", "Q3", "Q4"]
seriesA = Series("Product A", [120, 150, 180, 210])
seriesB = Series("Product B", [90, 110, 140, 160])
barChart = BarChart(labelsQ, [seriesA, seriesB], "grouped", "Quarter", "Revenue (k)", 220)
lineChart = LineChart(labelsQ, [seriesA, seriesB], "natural", "Quarter", "Revenue (k)", 220)
areaChart = AreaChart(labelsQ, [seriesA], "step", "Quarter", "Revenue (k)", 200)
hbarChart = HorizontalBarChart(labelsQ, [seriesA, seriesB], "stacked", "Revenue (k)", "Quarter")
pieChart = PieChart(["A", "B", "C"], [42, 31, 27], "donut", "circular")
sliceCpu = Slice("CPU", 72)
sliceMemory = Slice("Memory", 45)
radialChart = RadialChart([sliceCpu, sliceMemory])
radarSeriesA = Series("Hero", [8, 6, 9, 5])
radarSeriesB = Series("Villain", [6, 9, 4, 7])
radarChart = RadarChart(["Speed", "Power", "Agility", "Defense"], [radarSeriesA, radarSeriesB])
stackedBar = SingleStackedBarChart(["Direct", "Search", "Social"], [55, 30, 15])
scatterPointsA = [Point(1, 2, 1), Point(2, 4, 2), Point(3, 3, 1)]
scatterPointsB = [Point(1.5, 3), Point(2.5, 2)]
scatterA = ScatterSeries("Current", scatterPointsA)
scatterB = ScatterSeries("Previous", scatterPointsB)
scatterChart = ScatterChart([scatterA, scatterB], "Spend", "Revenue")
chartsRow1 = Stack([barChart, lineChart], "row", "m", "stretch", "start", true)
chartsRow2 = Stack([areaChart, pieChart], "row", "m", "stretch", "start", true)
chartsRow3 = Stack([radarChart, scatterChart], "row", "m", "stretch", "start", true)
chartsRow4 = Stack([hbarChart, radialChart, stackedBar], "row", "m", "stretch", "start", true)

tableNames = ["North", "South", "East"]
tableValues = [128400, 96700, 45200]
tableStatus = ["open", "closed", "open"]
colName = Col("Region", tableNames)
colValue = Col("Revenue", tableValues, "number")
colStatus = Col("Status", tableStatus)
tableBlock = Table([colName, colValue, colStatus])

editColumns = [{ type: "text", key: "sku", header: "SKU" }, { type: "number", key: "qty", header: "Qty" }, { type: "select", key: "status", header: "Status", options: [{ value: "open", label: "Open" }, { value: "done", label: "Done" }] }]
editRows = [{ id: "r1", values: ["A-100", "12", "open"] }, { id: "r2", values: ["B-220", "4", "done"] }]
editableBlock = EditableTable("inventory", editColumns, editRows)

entityRows = [{ left: "Seats", right: "12", rightVariant: "number" }, { left: "Storage", right: "512 GB", rightVariant: "number" }]
entityHeader = { left: "Plan", right: "Team" }
entityFooter = { left: "Total", right: "$480", rightVariant: "number" }
entityBlock = EntityList(entityRows, "default", entityHeader, entityFooter)

li1 = ListItem("Design review", "Thursday 10:00", null, "Open", @ToAssistant("Open design review"))
li2 = ListItem("Ship renderer", "Friday 16:00", null, "Open", @ToAssistant("Ship renderer"))
listBlock = ListBlock([li1, li2], "number", "default")

formBlock = Form("contact", formButtons, [nameField, emailField, countryField, bioField, dateField, sliderField, cbGroup, radioGroup, swGroup, chipsGroup, optionGroup])
formButtons = Buttons([submitButton, cancelButton], "row")
submitButton = Button("Submit", @ToAssistant("Submit contact"), "primary")
cancelButton = Button("Cancel", @Reset($query), "secondary")
nameField = FormControl("Full name", nameInput, "As it appears on your ID")
nameInput = Input("fullname", "Ada Lovelace", "text", { required: true })
emailField = FormControl("Email", emailInput)
emailInput = Input("email", "you@example.com", "email", { required: true, email: true })
countryField = FormControl("Country", countrySelect)
countrySelect = Select("country", countryItems, "Choose a country", { required: true }, $query, "medium")
countryItems = [SelectItem("us"), SelectItem("uk")]
bioField = FormControl("Bio", bioArea)
bioArea = TextArea("bio", "Tell us about yourself", 3)
dateField = FormControl("Start date", dateFieldInput)
dateFieldInput = DatePicker("start", "single", null, $date)
sliderField = FormControl("Budget", budgetSlider)
budgetSlider = Slider("budget", "continuous", 0, 100, 5, [40], "Budget", null, $slider)
cbGroup = CheckBoxGroup("interests", cbItems, null, $cb)
cbItems = [CheckBoxItem("news", null, null, true), CheckBoxItem("offers", null, null, false)]
radioGroup = RadioGroup("plan", radioItems, "one", null, $radio)
radioItems = [RadioItem("Starter", "Free forever", "one"), RadioItem("Pro", "$20 per seat", "two")]
swGroup = SwitchGroup("alerts", swItems, "card", $sw)
swItems = [SwitchItem("email", null, "card", true), SwitchItem("push", null, "card", false)]
chipsGroup = Chips("tags", "multiple", chipItems, null, ["a"])
chipItems = [ChipItem("a", "Alpha", null, false), ChipItem("b", "Beta", null, false)]
optionGroup = OptionCards("options", "single", optionItems, null, "o1")
optionItems = [OptionCard("o1", "Starter", "$0 per month", null, false), OptionCard("o2", "Pro", "$20 per month", null, false)]

imageRow = Stack([imageWidget, imageGallery], "row", "m", "stretch", "start", true)
imageWidget = Image("Quarterly chart", null)
imageBlockWidget = ImageBlock("https://example.com/hero.png", "Hero")
imageGallery = ImageGallery([{ src: "https://example.com/1.png", alt: "One", details: "First" }, { src: "https://example.com/2.png", alt: "Two", details: "Second" }])
imageTextRow = Stack([imageTextWidget, imageTextLargeWidget], "row", "m", "stretch", "start", true)
imageTextWidget = ImageText("https://example.com/a.png", "Avatar", "Ada Lovelace", "Engineering", true, "horizontal", 56)
imageTextLargeWidget = ImageTextLarge("https://example.com/b.png", "Team", "Platform team", "Six engineers", false)

codeBlock = CodeBlock("cpp", "int total = 0;\nfor (int i = 0; i < 3; i++) {\n  total += i;\n}\nreturn total;")

markdownBlock = MarkDownRenderer(markdownText, "sunk")
markdownText = "# Release notes\n\nShipped **streaming** tables, `ImPlot` charts and *reactive* bindings.\n\n- Native renderer\n- 86 components\n\n> Every prop is positionally typed.\n\n[Docs](https://www.openui.com/docs)\n\n```python\nprint(\"hi\")\n```"

followUp = FollowUpBlock([fu1, fu2])
fu1 = FollowUpItem("Tell me about the chart component")
fu2 = FollowUpItem("Show a form example")

nestedStack = Stack([tagWidget, tagBlock], "row", "s", "center", "between", false)

actionRow = Stack([counterText, actionSet, actionReset, actionAsk, actionOpen], "row", "s", "center", "start", true)
counterText = Text("text", "Count: " + $count)
actionSet = Button("Increment", Action([@Set($count, $count + 1)]), "primary")
actionReset = Button("Reset", Action([@Reset($count)]), "tertiary")
actionAsk = Button("Ask assistant", @ToAssistant("Summarize the dashboard"), "secondary")
actionOpen = Button("Open docs", @OpenUrl("https://www.openui.com/docs"), "tertiary")
)OUI";

// ─── Interaction programs ───────────────────────────────────────────────────

const char* kActionProgram = R"OUI(
$count = 0
$query = ""
root = Stack([counterText, search, increment, resetCount, ask, openDocs], "column", "s")
counterText = Text("text", "Count: " + $count)
search = Input("search", "Type here", "text", null, $query)
increment = Button("Increment", Action([@Set($count, $count + 1)]), "primary")
resetCount = Button("Reset", Action([@Reset($count)]), "tertiary")
ask = Button("Ask", @ToAssistant("Hello from the test"), "secondary")
openDocs = Button("Docs", @OpenUrl("https://www.openui.com/docs"), "tertiary")
)OUI";

const char* kFormProgram = R"OUI(
root = Stack([form], "column", "l")
form = Form("contact", btns, [nameField])
btns = Buttons([submit], "row")
submit = Button("Submit", @ToAssistant("Submit contact"), "primary")
nameField = FormControl("Full name", nameInput)
nameInput = Input("fullname", "Your name", "text", { required: true })
)OUI";

} // namespace

int main(int argc, char** argv) {
  HeadlessContext context;
  const std::string specPath = standardLibraryPath(argc, argv);
  const json spec = json::parse(readFile(specPath));
  const json& components = spec["components"];

  std::printf("openui_imgui component coverage\n");
  std::printf("spec: %s (%zu components)\n", specPath.c_str(), components.size());

  // ── 1. Library parity ──
  section("library parity with spec/standard_library_86.json");
  expect(components.size() == 86, "the spec lists 86 components");
  LibrarySpec library = fullStandardLibrary();
  expect(library.components.size() == 86,
         "fullStandardLibrary() has 86 components (got " +
             std::to_string(library.components.size()) + ")");
  expect(library.root == "Stack", "root component is Stack");
  const ParamMap catalog = library.compile();

  std::set<std::string> specNames;
  for (auto it = components.begin(); it != components.end(); ++it) specNames.insert(it.key());
  size_t propMismatches = 0;
  size_t bindableMismatches = 0;
  for (const auto& name : specNames) {
    const json& definition = components[name];
    const auto* compiled = catalog.components.find(name);
    if (!compiled) {
      expect(false, "library is missing component " + name);
      continue;
    }
    std::vector<std::string> wantProps;
    for (const auto& prop : definition["props"]) wantProps.push_back(prop.get<std::string>());
    std::vector<std::string> gotProps;
    for (const auto& param : compiled->params) gotProps.push_back(param.name);
    if (wantProps != gotProps) {
      propMismatches++;
      std::string message = "prop order mismatch for " + name + ": want";
      for (const auto& p : wantProps) message += " " + p;
      message += " | got";
      for (const auto& p : gotProps) message += " " + p;
      expect(false, message);
    }
    std::set<std::string> wantBindable;
    for (const auto& prop : definition["bindable"]) wantBindable.insert(prop.get<std::string>());
    if (wantBindable != library.bindableOf(name)) bindableMismatches++;
  }
  expect(propMismatches == 0, "every component keeps the exact positional prop order");
  expect(bindableMismatches == 0, "every bindable flag matches the spec");

  LibrarySpec standard = standardLibrary();
  expect(standard.components.size() == 82,
         "openuiLibrary subset has 82 components (got " + std::to_string(standard.components.size()) +
             ")");
  expect(!standard.hasComponent("FollowUpBlock"), "openuiLibrary excludes chat-only components");
  LibrarySpec chat = chatLibrary();
  expect(chat.root == "Card", "chat library root is Card");
  expect(chat.hasComponent("FollowUpBlock") && chat.hasComponent("SectionBlock"),
         "chat library includes follow-up and section blocks");
  expect(!chat.hasComponent("Stack") && !chat.hasComponent("Modal"),
         "chat library excludes Stack and Modal");

  const PromptOptions options = standardPromptOptions();
  expect(!options.examples.empty() && !options.additionalRules.empty(),
         "standardPromptOptions() carries examples and rules");
  const std::string prompt = generateSystemPrompt(library, options);
  expect(prompt.find("BarChart") != std::string::npos && prompt.find("Stack") != std::string::npos,
         "generated prompt mentions components");

  // ── 2. Registry coverage ──
  section("registry coverage (86/86)");
  ImGuiRenderer renderer(library);
  std::set<std::string> registered;
  for (const auto& name : renderer.registeredComponents()) registered.insert(name);
  expect(registered.size() == 86,
         "registered component count is 86 (got " + std::to_string(registered.size()) + ")");
  std::set<std::string> missingRegistry;
  for (const auto& name : specNames)
    if (!renderer.hasComponent(name)) missingRegistry.insert(name);
  expect(missingRegistry.empty(), "missing renderers: " + joinMissing(specNames, registered));

  // ── 3. Full program through the renderer ──
  section("all 86 components in one program");
  renderer.onCustomAction([](const std::string&, const Value&) {});
  const bool mounted = renderer.mountProgram(kCoverageProgram);
  expect(mounted, "the coverage program mounts");
  expect(renderer.parseErrorCount() == 0,
         "0 parse errors (got " + std::to_string(renderer.parseErrorCount()) + ")");
  const ParseResult& parsed = renderer.runtime().parseResult();
  expect(parsed.meta.unresolved.empty(), "0 unresolved references");
  expect(parsed.meta.orphaned.empty(), "0 orphaned statements");
  expect(!parsed.meta.incomplete, "the program is complete");

  std::set<std::string> treeTypes;
  collectTypes(renderer.runtime().tree(), treeTypes);
  std::set<std::string> missingTree;
  for (const auto& name : specNames)
    if (!treeTypes.count(name)) missingTree.insert(name);
  expect(missingTree.empty(), "the tree instantiates every component: " + joinMissing(specNames, treeTypes));

  int vertices = 0;
  for (int i = 0; i < 4; i++) vertices = frame(renderer, 8000.0f);
  expect(vertices > 0, "the headless frame produced draw data (" + std::to_string(vertices) +
                           " vertices)");
  expect(renderer.renderedElements() > 86,
         "rendered element count exceeds the component count (" +
             std::to_string(renderer.renderedElements()) + ")");
  expect(renderer.unresolvedElements() == 0,
         "0 unsupported components rendered (got " +
             std::to_string(renderer.unresolvedElements()) + ")");
  std::set<std::string> renderedTypes;
  for (const auto& entry : renderer.seenComponents()) renderedTypes.insert(entry.first);
  std::set<std::string> unrendered;
  size_t descriptors = 0;
  for (const auto& name : specNames) {
    if (renderedTypes.count(name)) continue;
    if (!renderer.isDataDescriptor(name)) unrendered.insert(name);
    else descriptors++;
  }
  expect(unrendered.empty(), "every component is rendered or an explicit data descriptor: " +
                                 joinMissing(specNames, renderedTypes));
  expect(descriptors + renderedTypes.size() == 86,
         "rendered types plus data descriptors cover all 86 components (" +
             std::to_string(renderedTypes.size()) + " + " + std::to_string(descriptors) + ")");
  std::printf("  rendered %d elements, %d component types, %d draw vertices\n",
              renderer.renderedElements(), static_cast<int>(renderedTypes.size()), vertices);
  expect(renderer.renderedElements() > 120,
         "the tree expands into more than 120 rendered elements");

  // A focused chart program proves the ImPlot path paints geometry (axes, bars, labels).
  {
    ImGuiRenderer charts(library);
    expect(charts.mountProgram(
               "root = Stack([bar])\nbar = BarChart([\"A\", \"B\", \"C\"], "
               "[Series(\"S\", [4, 7, 2])])"),
           "focused chart program mounts");
    int chartVertices = 0;
    for (int i = 0; i < 3; i++) chartVertices = frame(charts, 600.0f);
    expect(chartVertices > 400,
           "ImPlot draws axis and bar geometry (" + std::to_string(chartVertices) + " vertices)");
  }

  // Streaming: the same tree rendered while flagged incomplete still paints.
  renderer.updateProgram(kCoverageProgram, true);
  renderer.setStreamingReveal(true);
  const int streamingVertices = frame(renderer, 8000.0f);
  expect(streamingVertices > 0, "streaming frames still produce draw data");
  renderer.setStreamingReveal(false);

  // Light theme must render as well.
  applyTheme(ThemeMode::Light);
  const int lightVertices = frame(renderer, 8000.0f);
  expect(lightVertices > 0, "light theme renders draw data");
  applyTheme(ThemeMode::Dark);

  // ── 4. Interactions ──
  section("actions, bindings and validation");
  ImGuiRenderer actions(library);
  std::vector<std::string> messages;
  std::vector<std::string> urls;
  actions.onToAssistant([&messages](const std::string& message) { messages.push_back(message); });
  actions.onOpenUrl([&urls](const std::string& url) { urls.push_back(url); });
  expect(actions.mountProgram(kActionProgram), "action program mounts");
  frame(actions);

  actions.click("increment");
  frame(actions);
  expect(openui::toNumber(actions.runtime().store().get("$count")) == 1.0,
         "@Set incremented $count to 1");
  actions.click("increment");
  frame(actions);
  expect(openui::toNumber(actions.runtime().store().get("$count")) == 2.0,
         "@Set incremented $count to 2");
  actions.click("resetCount");
  frame(actions);
  expect(openui::toNumber(actions.runtime().store().get("$count")) == 0.0,
         "@Reset restored the declared default");

  expect(actions.typeInto("search", "hello world"), "typeInto found the bound Input");
  frame(actions);
  expect(displayText(actions.runtime().store().get("$query")) == "hello world",
         "two-way $binding stored the typed text");

  messages.clear();
  actions.click("ask");
  frame(actions);
  expect(messages.size() == 1 && messages.front() == "Hello from the test",
         "@ToAssistant reached the host callback");

  urls.clear();
  actions.click("openDocs");
  frame(actions);
  expect(urls.size() == 1 && urls.front() == "https://www.openui.com/docs",
         "@OpenUrl reached the host callback");

  // Action plans carried by non-Button surfaces (card blocks, icon buttons).
  {
    auto plan = std::make_shared<ActionPlan>();
    ActionStep copy;
    copy.type = "custom_action";
    copy.name = "CopyToClipboard";
    copy.params = Value::object({{"text", Value::string("copied text")}});
    copy.own = true;
    plan->steps.push_back(copy);
    actions.triggerAction(Value::plan(plan), "Copy");
    frame(actions);
    const char* clipboard = ImGui::GetClipboardText();
    expect(clipboard != nullptr && std::string(clipboard) == "copied text",
           "@CopyToClipboard writes the ImGui clipboard");
    expect(!actions.toasts().empty(), "a clipboard toast is queued");

    std::string customName;
    Value customParams;
    actions.onCustomAction([&customName, &customParams](const std::string& name,
                                                       const Value& params) {
      customName = name;
      customParams = params;
    });
    auto customPlan = std::make_shared<ActionPlan>();
    ActionStep custom;
    custom.type = "custom_action";
    custom.name = "DoThing";
    custom.params = Value::object({{"amount", Value::number(3)}});
    custom.own = true;
    customPlan->steps.push_back(custom);
    actions.triggerAction(Value::plan(customPlan), "Custom");
    frame(actions);
    expect(customName == "DoThing" && openui::toNumber(customParams.get("amount")) == 3.0,
           "custom actions reach the host with their params");
  }

  // Form validation.
  ImGuiRenderer forms(library);
  std::vector<std::string> formMessages;
  std::vector<ActionEvent> events;
  forms.onToAssistant([&formMessages](const std::string& message) {
    formMessages.push_back(message);
  });
  forms.onActionEvent([&events](const ActionEvent& event) { events.push_back(event); });
  expect(forms.mountProgram(kFormProgram), "form program mounts");
  frame(forms);

  forms.click("submit");
  frame(forms);
  expect(formMessages.empty(), "an invalid form does not submit");
  const FormFieldState* errorState = forms.field("contact", "fullname");
  expect(errorState != nullptr && !errorState->error.empty(),
         "the required field shows an inline error");
  expect(!forms.toasts().empty(), "a validation toast is queued");

  expect(forms.typeInto("nameInput", "Ada Lovelace"), "typing into a form field works");
  frame(forms);
  expect(displayText(forms.runtime().getFieldValue("contact", "fullname")) == "Ada Lovelace",
         "the form-scoped field value is stored on the form");
  forms.click("submit");
  frame(forms);
  expect(formMessages.size() == 1 && formMessages.front() == "Submit contact",
         "a valid form submits through the host callback");
  expect(!events.empty() && events.back().hasFormName && events.back().formName == "contact",
         "the emitted event carries the form name");
  const Value* submitted = events.back().formState.find("contact");
  expect(submitted != nullptr && submitted->tag() == Value::Tag::Object,
         "the emitted event carries the form payload");

  section("theme and icons");
  const DesignTokens& design = tokens();
  expect(design.color.series[0].w > 0.0f && design.color.surface.w > 0.0f,
         "design tokens carry a full palette");
  expect(space(Space::M) > 0.0f && radius(Radius::L) > 0.0f, "spacing and radius scales are set");
  expect(iconNames().size() >= 60,
         "the procedural icon set is complete (" + std::to_string(iconNames().size()) + " icons)");
  expect(hasIcon("circle-dollar-sign") && hasIcon("arrow-trending-up") && hasIcon("plane"),
         "kebab-case lucide names resolve through the alias table");
  expect(resolveIconName("definitely-not-an-icon", "finance") == "dollar-sign",
         "unknown icons fall back through their category");
  expect(renderer.componentCategory("BarChart") == "charts",
         "components carry a category for registry introspection");

  section("summary");
  std::printf("%d checks, %d failures\n", gChecks, gFailures);
  if (gFailures == 0) std::printf("RESULT: PASS\n");
  else std::printf("RESULT: FAIL\n");
  return gFailures == 0 ? 0 : 1;
}
