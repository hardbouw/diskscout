//! The main window: sidebar, folder header, table and status bar, and the model behind them.
//! Mirrors `AppModel.swift` and `Views.swift` in the Mac app.

use std::cell::RefCell;
use std::path::{Path, PathBuf};
use std::rc::{Rc, Weak};
use std::sync::Arc;
use std::time::Duration;

use adw::prelude::*;
use gtk::{gdk, gio, glib, pango};

use diskscout::cache::{Remembered, SizeCache};
use diskscout::format::format_bytes;
use diskscout::fsutil::{home_dir, now, parent_path, volume_info, VolumeInfo};
use diskscout::listing::{display_name, list_directory, Entry, EntryKind};
use diskscout::mounts::MountTable;
use diskscout::scan::{ScanJob, ScanSnapshot, ScanStatus, Scanner};
use diskscout::settings::{Settings, MAX_DEPTH};
use diskscout::status::{format_age, FolderState};

use crate::entry_object::EntryObject;

/// Inside Flatpak, `/` is the sandbox, not the computer, so there's no Computer location.
pub fn in_flatpak() -> bool {
    Path::new("/.flatpak-info").exists()
}

#[derive(Default)]
struct State {
    path: PathBuf,
    entries: Vec<Entry>,
    items: Vec<EntryObject>,
    total: Option<Remembered>,
    volume: Option<VolumeInfo>,
    loading: bool,
    load_error: Option<String>,
    job: Option<Arc<ScanJob>>,
    snapshot: Option<ScanSnapshot>,
    back: Vec<PathBuf>,
    forward: Vec<PathBuf>,
    auto_tried_for: Option<PathBuf>,
    browse_token: u64,
    poll: Option<glib::SourceId>,
}

impl State {
    fn folder_state(&self, auto_calculate: bool) -> FolderState<'_> {
        FolderState {
            path: &self.path,
            entries: &self.entries,
            job: self.snapshot.as_ref(),
            auto_calculate,
            now: now(),
        }
    }

    fn job_is_active(&self) -> bool {
        self.snapshot.as_ref().is_some_and(ScanSnapshot::is_active)
    }
}

struct Widgets {
    split_view: adw::NavigationSplitView,
    content_page: adw::NavigationPage,
    title: adw::WindowTitle,
    scan_button: gtk::Button,
    scan_icon: gtk::Button,
    crumbs: gtk::Box,
    crumbs_scroller: gtk::ScrolledWindow,
    total_label: gtk::Label,
    volume_box: gtk::Box,
    volume_label: gtk::Label,
    volume_bar: gtk::ProgressBar,
    stack: gtk::Stack,
    error_page: adw::StatusPage,
    store: gio::ListStore,
    selection: gtk::MultiSelection,
    column_view: gtk::ColumnView,
    sorters: RefCell<Vec<gtk::CustomSorter>>,
    context_menu: gtk::PopoverMenu,
    locations: gtk::ListBox,
    drives: gtk::ListBox,
    drives_heading: gtk::Label,
    sidebar_rows: RefCell<Vec<(gtk::ListBoxRow, PathBuf)>>,
    spinner: gtk::Spinner,
    status_label: gtk::Label,
    hint_label: gtk::Label,
    count_label: gtk::Label,
}

pub struct Inner {
    window: adw::ApplicationWindow,
    cache: Arc<SizeCache>,
    scanner: Scanner,
    settings: RefCell<Settings>,
    state: RefCell<State>,
    w: Widgets,
    home: PathBuf,
}

pub type DiskScoutWindow = Rc<Inner>;

fn icon_button(icon: &str, tooltip: &str, action: &str) -> gtk::Button {
    let button = gtk::Button::builder().icon_name(icon).tooltip_text(tooltip).action_name(action).build();
    button.update_property(&[gtk::accessible::Property::Label(tooltip)]);
    button
}

fn heading(text: &str) -> gtk::Label {
    let label = gtk::Label::builder().label(text).xalign(0.0).margin_start(12).margin_top(12).margin_bottom(6).build();
    label.add_css_class("heading");
    label.add_css_class("dim-label");
    label
}

pub fn build(app: &adw::Application, cache: Arc<SizeCache>, settings: Settings) -> DiskScoutWindow {
    let window = adw::ApplicationWindow::builder()
        .application(app)
        .title("Disk Scout")
        .default_width(1080)
        .default_height(700)
        .width_request(360)
        .height_request(360)
        .build();

    // Sidebar
    let locations = gtk::ListBox::builder().css_classes(["navigation-sidebar"]).build();
    let drives = gtk::ListBox::builder().css_classes(["navigation-sidebar"]).build();
    let drives_heading = heading("Drives");
    let sidebar_box = gtk::Box::new(gtk::Orientation::Vertical, 0);
    sidebar_box.append(&heading("Locations"));
    sidebar_box.append(&locations);
    sidebar_box.append(&drives_heading);
    sidebar_box.append(&drives);
    let sidebar_view = adw::ToolbarView::new();
    sidebar_view.add_top_bar(&adw::HeaderBar::new());
    sidebar_view.set_content(Some(&gtk::ScrolledWindow::builder()
        .hscrollbar_policy(gtk::PolicyType::Never)
        .child(&sidebar_box)
        .build()));
    let sidebar_page = adw::NavigationPage::builder().title("Disk Scout").tag("sidebar").child(&sidebar_view).build();

    // Header bar
    let title = adw::WindowTitle::new("Disk Scout", "");
    let header = adw::HeaderBar::builder().title_widget(&title).build();
    let nav = gtk::Box::builder().css_classes(["linked"]).build();
    nav.append(&icon_button("go-previous-symbolic", "Back", "win.back"));
    nav.append(&icon_button("go-next-symbolic", "Forward", "win.forward"));
    header.pack_start(&nav);
    let up_button = icon_button("go-up-symbolic", "Enclosing Folder", "win.up");
    header.pack_start(&up_button);
    let refresh_button = icon_button("view-refresh-symbolic", "Refresh", "win.refresh");
    header.pack_start(&refresh_button);
    let menu_button = gtk::MenuButton::builder()
        .icon_name("open-menu-symbolic")
        .tooltip_text("Main Menu")
        .menu_model(&main_menu())
        .primary(true)
        .build();
    menu_button.update_property(&[gtk::accessible::Property::Label("Main Menu")]);
    header.pack_end(&menu_button);
    let scan_button = gtk::Button::builder().label("Calculate Sizes").action_name("win.calculate").build();
    header.pack_end(&scan_button);
    // Narrow windows show the same button as an icon.
    let scan_icon = icon_button("accessories-calculator-symbolic", "Calculate Sizes", "win.calculate");
    scan_icon.set_visible(false);
    header.pack_end(&scan_icon);

    // Folder header: name, total, path and the volume gauge
    let total_label = gtk::Label::builder().xalign(0.0).build();
    total_label.add_css_class("title-2");
    total_label.add_css_class("numeric");
    total_label.add_css_class("accent");
    let crumbs = gtk::Box::new(gtk::Orientation::Horizontal, 2);
    let crumbs_scroller = gtk::ScrolledWindow::builder()
        .vscrollbar_policy(gtk::PolicyType::Never)
        .hscrollbar_policy(gtk::PolicyType::External)
        .child(&crumbs)
        .hexpand(true)
        .build();
    let left = gtk::Box::new(gtk::Orientation::Vertical, 2);
    left.set_hexpand(true);
    left.append(&total_label);
    left.append(&crumbs_scroller);
    let volume_label = gtk::Label::builder().xalign(1.0).css_classes(["caption", "dim-label", "numeric"]).build();
    let volume_bar = gtk::ProgressBar::builder().width_request(180).css_classes(["volume-bar"]).build();
    let volume_box = gtk::Box::builder().orientation(gtk::Orientation::Vertical).spacing(6).valign(gtk::Align::End).build();
    volume_box.append(&volume_label);
    volume_box.append(&volume_bar);
    let folder_header = gtk::Box::builder()
        .spacing(16)
        .margin_start(16).margin_end(16).margin_top(6).margin_bottom(10)
        .build();
    folder_header.append(&left);
    // The gauge sits in its own slot so narrow windows can hide it without fighting `refresh`.
    let volume_slot = gtk::Box::new(gtk::Orientation::Vertical, 0);
    volume_slot.append(&volume_box);
    folder_header.append(&volume_slot);

    // Table
    let store = gio::ListStore::new::<EntryObject>();
    let column_view = gtk::ColumnView::builder().show_column_separators(false).reorderable(false).build();
    column_view.add_css_class("data-table");
    column_view.update_property(&[gtk::accessible::Property::Label("Folder contents")]);
    let sort_model = gtk::SortListModel::new(Some(store.clone()), column_view.sorter());
    let selection = gtk::MultiSelection::new(Some(sort_model));
    column_view.set_model(Some(&selection));
    let table_scroller = gtk::ScrolledWindow::builder().child(&column_view).vexpand(true).build();
    let context_menu = gtk::PopoverMenu::builder().has_arrow(false).halign(gtk::Align::Start).build();
    context_menu.set_parent(&column_view);

    let loading = gtk::Spinner::builder().spinning(true).width_request(32).height_request(32)
        .halign(gtk::Align::Center).valign(gtk::Align::Center).build();
    let empty = adw::StatusPage::builder().icon_name("folder-symbolic").title("This folder is empty").build();
    let error_page = adw::StatusPage::builder()
        .icon_name("action-unavailable-symbolic")
        .title("Couldn't Open This Folder")
        .build();
    let stack = gtk::Stack::new();
    stack.add_named(&table_scroller, Some("table"));
    stack.add_named(&loading, Some("loading"));
    stack.add_named(&empty, Some("empty"));
    stack.add_named(&error_page, Some("error"));

    // Status bar
    let spinner = gtk::Spinner::new();
    let status_label = gtk::Label::builder().xalign(0.0).hexpand(true).ellipsize(pango::EllipsizeMode::Middle).build();
    status_label.add_css_class("dim-label");
    let hint_label = gtk::Label::builder()
        .label("Some items need administrator rights")
        .tooltip_text("Folders that belong to other users or the system can't be read by Disk Scout. \
They're counted as unreadable and left out of the totals.")
        .build();
    hint_label.add_css_class("dim-label");
    let count_label = gtk::Label::builder().css_classes(["dim-label", "numeric"]).build();
    let status_bar = gtk::Box::builder().spacing(8).margin_start(12).margin_end(12).margin_top(6).margin_bottom(6).build();
    status_bar.add_css_class("caption");
    status_bar.append(&spinner);
    status_bar.append(&status_label);
    status_bar.append(&hint_label);
    status_bar.append(&count_label);

    let content = gtk::Box::new(gtk::Orientation::Vertical, 0);
    content.append(&folder_header);
    content.append(&gtk::Separator::new(gtk::Orientation::Horizontal));
    content.append(&stack);
    let content_view = adw::ToolbarView::new();
    content_view.add_top_bar(&header);
    content_view.set_content(Some(&content));
    content_view.add_bottom_bar(&status_bar);
    content_view.set_bottom_bar_style(adw::ToolbarStyle::Raised);
    let content_page = adw::NavigationPage::builder().title("Disk Scout").tag("content").child(&content_view).build();

    let split_view = adw::NavigationSplitView::builder()
        .sidebar(&sidebar_page)
        .content(&content_page)
        .min_sidebar_width(170.0)
        .max_sidebar_width(260.0)
        .show_content(true)
        .build();
    window.set_content(Some(&split_view));

    let inner = Rc::new(Inner {
        window,
        cache: cache.clone(),
        scanner: Scanner::start(cache),
        settings: RefCell::new(settings),
        state: RefCell::new(State::default()),
        w: Widgets {
            split_view, content_page, title, scan_button, scan_icon, crumbs, crumbs_scroller, total_label, volume_box,
            volume_label, volume_bar, stack, error_page, store, selection, column_view, sorters: RefCell::new(vec![]),
            context_menu, locations, drives, drives_heading, sidebar_rows: RefCell::new(vec![]),
            spinner, status_label, hint_label, count_label,
        },
        home: home_dir(),
    });
    // Kept for re-sorting as sizes arrive.
    inner.w.sorters.replace(add_columns(&inner));

    // Narrow windows: first the sidebar collapses, then the extras go.
    // When several breakpoints match, the last one added applies, so the second repeats the first.
    let columns = inner.w.column_view.columns();
    let column = |i| columns.item(i).and_downcast::<gtk::ColumnViewColumn>().expect("column");
    let hidden = false.to_value();
    let collapse = adw::Breakpoint::new(adw::BreakpointCondition::parse("max-width: 640sp").expect("valid condition"));
    collapse.add_setter(&inner.w.split_view, "collapsed", Some(&true.to_value()));
    inner.window.add_breakpoint(collapse);
    let compact = adw::Breakpoint::new(adw::BreakpointCondition::parse("max-width: 520sp").expect("valid condition"));
    compact.add_setter(&inner.w.split_view, "collapsed", Some(&true.to_value()));
    compact.add_setter(&volume_slot, "visible", Some(&hidden));
    compact.add_setter(&refresh_button, "visible", Some(&hidden));
    compact.add_setter(&up_button, "visible", Some(&hidden));
    compact.add_setter(&inner.w.scan_button, "visible", Some(&hidden));
    compact.add_setter(&inner.w.scan_icon, "visible", Some(&true.to_value()));
    compact.add_setter(&column(2), "visible", Some(&hidden));
    compact.add_setter(&column(3), "visible", Some(&hidden));
    compact.add_setter(&column(1), "fixed-width", Some(&150.to_value()));
    inner.window.add_breakpoint(compact);
    connect(&inner);
    add_actions(&inner);
    inner.refresh_volumes();

    let last = inner.settings.borrow().last_path.clone().filter(|p| p.is_dir() && (!in_flatpak() || p != Path::new("/")));
    inner.open(last.unwrap_or_else(|| inner.home.clone()), false);
    inner
}

fn main_menu() -> gio::Menu {
    let menu = gio::Menu::new();
    let go = gio::Menu::new();
    go.append(Some("Home"), Some("win.home"));
    if !in_flatpak() { go.append(Some("Computer"), Some("win.computer")); }
    menu.append_section(None, &go);

    let sizes = gio::Menu::new();
    sizes.append(Some("Recalculate Everything Here"), Some("win.recalculate"));
    sizes.append(Some("Auto-calculate"), Some("win.auto-calculate"));
    let depth = gio::Menu::new();
    for level in 1..=MAX_DEPTH as i32 {
        let item = gio::MenuItem::new(Some(&format!("{level} level{} deep", if level == 1 { "" } else { "s" })), None);
        item.set_action_and_target_value(Some("win.depth"), Some(&level.to_variant()));
        depth.append_item(&item);
    }
    sizes.append_submenu(Some("Depth"), &depth);
    sizes.append(Some("Forget Remembered Sizes"), Some("win.forget-sizes"));
    menu.append_section(None, &sizes);

    let app = gio::Menu::new();
    app.append(Some("Keyboard Shortcuts"), Some("app.shortcuts"));
    app.append(Some("About Disk Scout"), Some("app.about"));
    menu.append_section(None, &app);
    menu
}

fn object_entry(object: &glib::Object) -> &EntryObject {
    object.downcast_ref::<EntryObject>().expect("table rows are EntryObjects")
}

fn sorter(compare: impl Fn(&Entry, &Entry) -> std::cmp::Ordering + 'static) -> gtk::CustomSorter {
    gtk::CustomSorter::new(move |a, b| {
        object_entry(a).with_entry(|a| object_entry(b).with_entry(|b| compare(a, b))).into()
    })
}

fn sort_bytes(entry: &Entry) -> i64 {
    entry.bytes.unwrap_or(-1)
}

fn modified_text(seconds: i64) -> String {
    glib::DateTime::from_unix_local(seconds)
        .and_then(|d| d.format("%e %b %Y, %H:%M"))
        .map(|s| s.trim().to_string())
        .unwrap_or_default()
}

fn icon_for(entry: &Entry) -> gio::Icon {
    let name = match entry.kind {
        EntryKind::Folder => return gio::ThemedIcon::new("folder-symbolic").upcast(),
        EntryKind::Link => return gio::ThemedIcon::new("emblem-symbolic-link-symbolic").upcast(),
        EntryKind::Unknown => return gio::ThemedIcon::new("action-unavailable-symbolic").upcast(),
        _ => entry.name.as_str(),
    };
    let (content_type, _) = gio::content_type_guess(Some(name), None);
    gio::content_type_get_symbolic_icon(&content_type)
}

/// Adds the four columns and returns their sorters (name, size, percent, modified).
fn add_columns(inner: &Rc<Inner>) -> Vec<gtk::CustomSorter> {
    let weak = Rc::downgrade(inner);
    let column_view = &inner.w.column_view;

    // Name: icon and name
    let factory = gtk::SignalListItemFactory::new();
    factory.connect_setup(glib::clone!(#[strong] weak, move |_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        let cell = gtk::Box::new(gtk::Orientation::Horizontal, 8);
        cell.append(&gtk::Image::new());
        cell.append(&gtk::Label::builder().xalign(0.0).ellipsize(pango::EllipsizeMode::Middle).build());
        add_context_gesture(&weak, item, &cell);
        item.set_child(Some(&cell));
    }));
    factory.connect_bind(|_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        let (Some(cell), Some(object)) = (item.child(), item.item()) else { return };
        let entry = object_entry(&object).entry();
        let image = cell.first_child().and_downcast::<gtk::Image>().expect("icon");
        let label = image.next_sibling().and_downcast::<gtk::Label>().expect("name");
        image.set_from_gicon(&icon_for(&entry));
        label.set_label(&entry.name);
        let tooltip = match &entry.error {
            Some(error) => format!("{}: {error}", entry.name),
            None => entry.name.clone(),
        };
        cell.set_tooltip_text(Some(&tooltip));
    });
    let name_sorter = sorter(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    let name = gtk::ColumnViewColumn::builder().title("Name").factory(&factory).expand(true).resizable(true)
        .sorter(&name_sorter).build();
    column_view.append_column(&name);

    // Size: a bar against the largest item, then the size
    let factory = gtk::SignalListItemFactory::new();
    factory.connect_setup(glib::clone!(#[strong] weak, move |_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        // The bar repeats the size label, so screen readers skip it.
        let bar = gtk::ProgressBar::builder().hexpand(true).valign(gtk::Align::Center).css_classes(["size-bar"])
            .accessible_role(gtk::AccessibleRole::Presentation).build();
        let label = gtk::Label::builder().xalign(1.0).width_chars(11).css_classes(["numeric"]).build();
        let cell = gtk::Box::new(gtk::Orientation::Horizontal, 8);
        cell.append(&bar);
        cell.append(&label);
        let row = item.property_expression("item");
        row.chain_property::<EntryObject>("size-label").bind(&label, "label", gtk::Widget::NONE);
        row.chain_property::<EntryObject>("dim")
            .chain_closure::<f64>(glib::closure!(|_: Option<glib::Object>, dim: bool| if dim { 0.55 } else { 1.0 }))
            .bind(&label, "opacity", gtk::Widget::NONE);
        row.chain_property::<EntryObject>("fraction")
            .chain_closure::<f64>(glib::closure!(|_: Option<glib::Object>, f: f64| f.max(0.0)))
            .bind(&bar, "fraction", gtk::Widget::NONE);
        row.chain_property::<EntryObject>("fraction")
            .chain_closure::<f64>(glib::closure!(|_: Option<glib::Object>, f: f64| if f < 0.0 { 0.0 } else { 1.0 }))
            .bind(&bar, "opacity", gtk::Widget::NONE);
        row.chain_property::<EntryObject>("size-tooltip").bind(&cell, "tooltip-text", gtk::Widget::NONE);
        add_context_gesture(&weak, item, &cell);
        item.set_child(Some(&cell));
    }));
    let size_sorter = sorter(|a, b| sort_bytes(a).cmp(&sort_bytes(b)));
    let size = gtk::ColumnViewColumn::builder().title("Size").factory(&factory).fixed_width(220).resizable(true)
        .sorter(&size_sorter).build();
    column_view.append_column(&size);

    // % of Folder
    let factory = gtk::SignalListItemFactory::new();
    factory.connect_setup(glib::clone!(#[strong] weak, move |_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        let label = gtk::Label::builder().xalign(1.0).css_classes(["numeric", "dim-label"]).build();
        item.property_expression("item").chain_property::<EntryObject>("percent").bind(&label, "label", gtk::Widget::NONE);
        add_context_gesture(&weak, item, &label);
        item.set_child(Some(&label));
    }));
    let percent_sorter = sorter(|a, b| sort_bytes(a).cmp(&sort_bytes(b)));
    let percent = gtk::ColumnViewColumn::builder().title("% of Folder").factory(&factory).fixed_width(100)
        .resizable(true).sorter(&percent_sorter).build();
    column_view.append_column(&percent);

    // Modified
    let factory = gtk::SignalListItemFactory::new();
    factory.connect_setup(glib::clone!(#[strong] weak, move |_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        let label = gtk::Label::builder().xalign(0.0).css_classes(["dim-label", "numeric"]).build();
        add_context_gesture(&weak, item, &label);
        item.set_child(Some(&label));
    }));
    factory.connect_bind(|_, item| {
        let item = item.downcast_ref::<gtk::ListItem>().expect("list item");
        let (Some(label), Some(object)) = (item.child().and_downcast::<gtk::Label>(), item.item()) else { return };
        label.set_label(&object_entry(&object).with_entry(|e| e.modified.map(modified_text).unwrap_or_default()));
    });
    let modified_sorter = sorter(|a, b| a.modified.unwrap_or(0).cmp(&b.modified.unwrap_or(0)));
    let modified = gtk::ColumnViewColumn::builder().title("Modified").factory(&factory).fixed_width(170)
        .resizable(true).sorter(&modified_sorter).build();
    column_view.append_column(&modified);

    column_view.sort_by_column(Some(&size), gtk::SortType::Descending);
    vec![name_sorter, size_sorter, percent_sorter, modified_sorter]
}

/// Right-click on a cell selects its row (unless it's already selected) and shows the menu.
fn add_context_gesture(weak: &Weak<Inner>, item: &gtk::ListItem, cell: &impl IsA<gtk::Widget>) {
    let gesture = gtk::GestureClick::builder().button(gdk::BUTTON_SECONDARY).build();
    gesture.connect_pressed(glib::clone!(#[strong] weak, #[weak] item, move |gesture, _, x, y| {
        let Some(inner) = weak.upgrade() else { return };
        let position = item.position();
        if position == gtk::INVALID_LIST_POSITION { return; }
        if !inner.w.selection.is_selected(position) {
            inner.w.selection.select_item(position, true);
        }
        let widget = gesture.widget().expect("gesture is attached");
        let point = widget
            .compute_point(&inner.w.column_view, &gtk::graphene::Point::new(x as f32, y as f32))
            .unwrap_or(gtk::graphene::Point::new(x as f32, y as f32));
        inner.show_context_menu(point.x() as i32, point.y() as i32);
        gesture.set_state(gtk::EventSequenceState::Claimed);
    }));
    cell.add_controller(gesture);
}

fn connect(inner: &Rc<Inner>) {
    let w = &inner.w;
    w.column_view.connect_activate(glib::clone!(#[weak] inner, move |_, position| {
        if let Some(object) = inner.w.selection.item(position) {
            inner.open_entry(&object_entry(&object).entry());
        }
    }));
    w.selection.connect_selection_changed(glib::clone!(#[weak] inner, move |_, _, _| inner.update_actions()));
    for list in [&w.locations, &w.drives] {
        list.connect_row_activated(glib::clone!(#[weak] inner, move |_, row| {
            let target = inner.w.sidebar_rows.borrow().iter().find(|(r, _)| r == row).map(|(_, p)| p.clone());
            if let Some(target) = target {
                inner.open(target, true);
                inner.w.split_view.set_show_content(true);
            }
        }));
    }

    // Shift+F10 and the Menu key open the context menu for the selection.
    let keys = gtk::ShortcutController::new();
    keys.add_shortcut(gtk::Shortcut::new(
        gtk::ShortcutTrigger::parse_string("<Shift>F10|Menu"),
        Some(gtk::CallbackAction::new(glib::clone!(#[weak] inner, #[upgrade_or] glib::Propagation::Proceed, move |_, _| {
            inner.show_context_menu(24, 40);
            glib::Propagation::Stop
        }))),
    ));
    w.column_view.add_controller(keys);

    let monitor = gio::VolumeMonitor::get();
    monitor.connect_mount_added(glib::clone!(#[weak] inner, move |_, _| inner.refresh_volumes()));
    monitor.connect_mount_removed(glib::clone!(#[weak] inner, move |_, _| inner.refresh_volumes()));
    monitor.connect_mount_changed(glib::clone!(#[weak] inner, move |_, _| inner.refresh_volumes()));
    // The monitor must outlive this function for its signals to keep arriving.
    unsafe { inner.window.set_data("volume-monitor", monitor) };
}

fn add_actions(inner: &Rc<Inner>) {
    let window = &inner.window;
    let simple = |name: &str, f: fn(&Rc<Inner>)| {
        let action = gio::SimpleAction::new(name, None);
        action.connect_activate(glib::clone!(#[weak] inner, move |_, _| f(&inner)));
        window.add_action(&action);
    };
    simple("back", Inner::go_back);
    simple("forward", Inner::go_forward);
    simple("up", Inner::go_up);
    simple("home", |i| i.open(i.home.clone(), true));
    if !in_flatpak() { simple("computer", |i| i.open("/".into(), true)); }
    simple("refresh", |i| i.reload());
    simple("calculate", Inner::scan_button_action);
    simple("recalculate", |i| i.start_scan(true, None));
    simple("forget-sizes", Inner::forget_sizes);
    simple("open-selected", |i| { if let [entry] = i.selected().as_slice() { i.open_entry(entry) } });
    simple("calculate-selected", |i| {
        if let [entry] = i.selected().as_slice() && entry.kind == EntryKind::Folder {
            i.start_scan(true, Some(entry.path.clone()));
        }
    });
    simple("show-in-files", |i| i.show_in_files(&i.selected()));
    simple("copy-paths", |i| i.copy_paths(&i.selected()));

    let (auto, depth) = { let s = inner.settings.borrow(); (s.auto_calculate, s.depth as i32) };
    let action = gio::SimpleAction::new_stateful("auto-calculate", None, &auto.to_variant());
    action.connect_change_state(glib::clone!(#[weak] inner, move |action, value| {
        let Some(on) = value.and_then(|v| v.get::<bool>()) else { return };
        action.set_state(&on.to_variant());
        inner.set_auto_calculate(on);
    }));
    window.add_action(&action);
    let action = gio::SimpleAction::new_stateful("depth", Some(glib::VariantTy::INT32), &depth.to_variant());
    action.connect_change_state(glib::clone!(#[weak] inner, move |action, value| {
        let Some(level) = value.and_then(|v| v.get::<i32>()).filter(|l| (1..=MAX_DEPTH as i32).contains(l)) else { return };
        action.set_state(&level.to_variant());
        let mut settings = inner.settings.borrow_mut();
        settings.depth = level as usize;
        settings.save_to(&Settings::default_file());
    }));
    window.add_action(&action);
}

impl Inner {
    pub fn window(&self) -> &adw::ApplicationWindow {
        &self.window
    }

    fn action(&self, name: &str) -> Option<gio::SimpleAction> {
        self.window.lookup_action(name).and_downcast::<gio::SimpleAction>()
    }

    fn set_enabled(&self, name: &str, enabled: bool) {
        if let Some(action) = self.action(name) { action.set_enabled(enabled); }
    }

    fn selected(&self) -> Vec<Entry> {
        let bitset = self.w.selection.selection();
        (0..bitset.size())
            .filter_map(|i| self.w.selection.item(bitset.nth(i as u32)))
            .map(|o| object_entry(&o).entry())
            .collect()
    }

    // MARK: Navigation

    pub fn open(self: &Rc<Self>, target: PathBuf, record: bool) {
        let token = {
            let mut state = self.state.borrow_mut();
            if record && !state.path.as_os_str().is_empty() && target != state.path {
                let previous = std::mem::take(&mut state.path);
                state.back.push(previous);
                state.forward.clear();
            }
            state.browse_token += 1;
            state.loading = true;
            state.load_error = None;
            state.path = target.clone();
            state.auto_tried_for = None;
            state.entries.clear();
            state.items.clear();
            state.browse_token
        };
        self.w.store.remove_all();
        self.update_location();
        self.refresh();

        let cache = self.cache.clone();
        glib::spawn_future_local(glib::clone!(#[weak(rename_to = inner)] self, async move {
            let listed = target.clone();
            let result = gio::spawn_blocking(move || {
                let entries = list_directory(&listed, &cache, MountTable::load().ok().as_ref());
                let volume = volume_info(&listed);
                let total = cache.get(&listed);
                (entries, volume, total)
            }).await;
            let Ok((entries, volume, total)) = result else { return };
            inner.finish_open(token, target, entries, volume, total);
        }));
    }

    fn finish_open(self: &Rc<Self>, token: u64, target: PathBuf, entries: Result<Vec<Entry>, String>,
                   volume: Option<VolumeInfo>, total: Option<Remembered>) {
        {
            let mut state = self.state.borrow_mut();
            if token != state.browse_token { return; }
            state.loading = false;
            state.volume = volume;
            state.total = total;
            match entries {
                Ok(list) => {
                    state.items = list.iter().cloned().map(EntryObject::new).collect();
                    state.entries = list;
                    let mut settings = self.settings.borrow_mut();
                    settings.last_path = Some(target);
                    settings.save_to(&Settings::default_file());
                }
                Err(message) => state.load_error = Some(message),
            }
            state.snapshot = state.job.as_ref().map(|j| j.snapshot());
        }
        let items = self.state.borrow().items.clone();
        self.w.store.splice(0, self.w.store.n_items(), &items);
        self.refresh();
        // Arrow keys and Enter work on the new listing straight away.
        if !items.is_empty() { self.w.column_view.grab_focus(); }
        if self.state.borrow().job_is_active() { self.start_polling() } else { self.maybe_auto_scan() }
    }

    fn open_entry(self: &Rc<Self>, entry: &Entry) {
        if entry.kind == EntryKind::Folder {
            self.open(entry.path.clone(), true);
        } else {
            gtk::FileLauncher::new(Some(&gio::File::for_path(&entry.path)))
                .launch(Some(&self.window), gio::Cancellable::NONE, |result| {
                    if let Err(error) = result { eprintln!("Couldn't open the file: {error}"); }
                });
        }
    }

    fn go_back(self: &Rc<Self>) {
        let target = {
            let mut state = self.state.borrow_mut();
            let Some(target) = state.back.pop() else { return };
            let current = state.path.clone();
            state.forward.push(current);
            target
        };
        self.open(target, false);
    }

    fn go_forward(self: &Rc<Self>) {
        let target = {
            let mut state = self.state.borrow_mut();
            let Some(target) = state.forward.pop() else { return };
            let current = state.path.clone();
            state.back.push(current);
            target
        };
        self.open(target, false);
    }

    fn go_up(self: &Rc<Self>) {
        let parent = parent_path(&self.state.borrow().path);
        if let Some(parent) = parent.filter(|p| !in_flatpak() || p != Path::new("/")) { self.open(parent, true); }
    }

    fn reload(self: &Rc<Self>) {
        let path = self.state.borrow().path.clone();
        self.open(path, false);
    }

    pub fn refresh_volumes(self: &Rc<Self>) {
        let mut drives = vec![];
        for mount in gio::VolumeMonitor::get().mounts() {
            if mount.is_shadowed() { continue; }
            let Some(path) = mount.root().path() else { continue };
            if path == Path::new("/") || path == self.home { continue; }
            drives.push((mount.name().to_string(), path, mount.symbolic_icon()));
        }
        let mut rows = vec![];
        self.w.locations.remove_all();
        self.w.drives.remove_all();
        let mut locations: Vec<(String, PathBuf, gio::Icon)> =
            vec![("Home".into(), self.home.clone(), gio::ThemedIcon::new("user-home-symbolic").upcast())];
        if !in_flatpak() {
            locations.push(("Computer".into(), "/".into(), gio::ThemedIcon::new("computer-symbolic").upcast()));
        }
        for (list, items) in [(&self.w.locations, locations), (&self.w.drives, drives.clone())] {
            for (name, path, icon) in items {
                let line = gtk::Box::new(gtk::Orientation::Horizontal, 10);
                line.append(&gtk::Image::from_gicon(&icon));
                line.append(&gtk::Label::builder().label(&name).xalign(0.0).ellipsize(pango::EllipsizeMode::End).build());
                let row = gtk::ListBoxRow::builder().child(&line).tooltip_text(path.to_string_lossy().as_ref()).build();
                list.append(&row);
                rows.push((row, path));
            }
        }
        self.w.drives_heading.set_visible(!drives.is_empty());
        self.w.drives.set_visible(!drives.is_empty());
        self.w.sidebar_rows.replace(rows);
        self.update_sidebar_selection();
    }

    fn update_sidebar_selection(&self) {
        let path = self.state.borrow().path.clone();
        self.w.locations.unselect_all();
        self.w.drives.unselect_all();
        for (row, target) in self.w.sidebar_rows.borrow().iter() {
            if *target == path && let Some(list) = row.parent().and_downcast::<gtk::ListBox>() {
                list.select_row(Some(row));
            }
        }
    }

    /// Title, path bar, history buttons and sidebar for a newly opened folder.
    fn update_location(self: &Rc<Self>) {
        let (path, can_back, can_forward) = {
            let state = self.state.borrow();
            (state.path.clone(), !state.back.is_empty(), !state.forward.is_empty())
        };
        let name = display_name(&path);
        self.w.title.set_title(&name);
        self.w.content_page.set_title(&name);
        self.window.set_title(Some(&format!("{name} — Disk Scout")));
        self.set_enabled("back", can_back);
        self.set_enabled("forward", can_forward);
        self.set_enabled("up", path != Path::new("/") && !(in_flatpak() && path.parent() == Some(Path::new("/"))));
        self.update_sidebar_selection();

        while let Some(child) = self.w.crumbs.first_child() { self.w.crumbs.remove(&child); }
        let mut parts: Vec<PathBuf> = path.ancestors().map(Path::to_path_buf).collect();
        parts.reverse();
        if in_flatpak() { parts.retain(|p| p != Path::new("/")); }
        let count = parts.len();
        for (index, part) in parts.into_iter().enumerate() {
            if index > 0 {
                let arrow = gtk::Image::from_icon_name("go-next-symbolic");
                arrow.add_css_class("dim-label");
                arrow.set_pixel_size(12);
                self.w.crumbs.append(&arrow);
            }
            let is_last = index + 1 == count;
            let button = gtk::Button::builder().label(display_name(&part)).css_classes(["flat", "crumb"]).build();
            if is_last { button.add_css_class("current"); } else { button.add_css_class("dim-label"); }
            button.set_sensitive(!is_last);
            button.connect_clicked(glib::clone!(#[weak(rename_to = inner)] self, move |_| inner.open(part.clone(), true)));
            self.w.crumbs.append(&button);
        }
        // Keep the current folder in view when the path is long.
        let adjustment = self.w.crumbs_scroller.hadjustment();
        glib::idle_add_local_once(move || adjustment.set_value(adjustment.upper()));
    }

    // MARK: Scanning

    fn scan_button_action(self: &Rc<Self>) {
        let (covers, missing) = {
            let state = self.state.borrow();
            let folder = state.folder_state(self.settings.borrow().auto_calculate);
            (folder.job_covers_here(), folder.has_missing_sizes())
        };
        if covers { self.cancel_scan() } else { self.start_scan(!missing, None) }
    }

    fn start_scan(self: &Rc<Self>, force: bool, target: Option<PathBuf>) {
        {
            let mut state = self.state.borrow_mut();
            let target = target.unwrap_or_else(|| state.path.clone());
            if let Some(job) = &state.job {
                let snapshot = job.snapshot();
                if snapshot.is_active() && !force && snapshot.covers(&target) {
                    drop(state);
                    self.start_polling();
                    return;
                }
                job.cancel();
            }
            let job = ScanJob::new(target, self.settings.borrow().depth, force);
            self.scanner.submit(job.clone());
            state.snapshot = Some(job.snapshot());
            state.job = Some(job);
        }
        self.refresh();
        self.start_polling();
    }

    fn cancel_scan(self: &Rc<Self>) {
        {
            let mut state = self.state.borrow_mut();
            if let Some(job) = &state.job { job.cancel(); }
            // Show "stopping" at once rather than waiting for the scan thread.
            if let Some(snapshot) = state.snapshot.as_mut().filter(|s| s.is_active()) {
                snapshot.status = ScanStatus::Cancelled;
            }
        }
        self.refresh();
    }

    fn maybe_auto_scan(self: &Rc<Self>) {
        let start = {
            let mut state = self.state.borrow_mut();
            let auto = self.settings.borrow().auto_calculate;
            let ready = auto && !state.loading && state.load_error.is_none() && !state.job_is_active()
                && state.auto_tried_for.as_ref() != Some(&state.path)
                && state.folder_state(auto).has_missing_sizes();
            if ready { state.auto_tried_for = Some(state.path.clone()); }
            ready
        };
        if start { self.start_scan(false, None); }
    }

    fn set_auto_calculate(self: &Rc<Self>, on: bool) {
        {
            let mut settings = self.settings.borrow_mut();
            settings.auto_calculate = on;
            settings.save_to(&Settings::default_file());
        }
        if on {
            self.state.borrow_mut().auto_tried_for = None;
            self.maybe_auto_scan();
        }
        self.refresh();
    }

    fn start_polling(self: &Rc<Self>) {
        if self.state.borrow().poll.is_some() { return; }
        let source = glib::timeout_add_local(Duration::from_millis(400), glib::clone!(
            #[weak(rename_to = inner)] self,
            #[upgrade_or] glib::ControlFlow::Break,
            move || inner.poll()
        ));
        self.state.borrow_mut().poll = Some(source);
    }

    fn poll(self: &Rc<Self>) -> glib::ControlFlow {
        let (was_covering, active) = {
            let mut state = self.state.borrow_mut();
            let was_covering = state.folder_state(true).job_covers_here();
            state.snapshot = state.job.as_ref().map(|j| j.snapshot());
            (was_covering, state.job_is_active())
        };
        self.apply_remembered_sizes();
        self.refresh();
        if active { return glib::ControlFlow::Continue; }
        self.state.borrow_mut().poll = None;
        // A scan of another folder just finished; now it's this folder's turn.
        if !was_covering { self.maybe_auto_scan(); }
        glib::ControlFlow::Break
    }

    fn apply_remembered_sizes(&self) {
        let mut state = self.state.borrow_mut();
        if state.loading { return; }
        let remembered = self.cache.children(&state.path);
        let mut changed = false;
        let State { entries, items, .. } = &mut *state;
        for (entry, item) in entries.iter_mut().zip(items.iter()) {
            if entry.kind != EntryKind::Folder { continue; }
            let Some(known) = remembered.get(&entry.name) else { continue };
            if entry.bytes != Some(known.bytes) || entry.sized_at != Some(known.at) {
                entry.bytes = Some(known.bytes);
                entry.sized_at = Some(known.at);
                item.set_size(entry.bytes, entry.sized_at);
                changed = true;
            }
        }
        state.total = self.cache.get(&state.path);
        drop(state);
        if changed {
            for sorter in &self.w.sorters.borrow()[1..3] { sorter.changed(gtk::SorterChange::Different); }
        }
    }

    fn forget_sizes(self: &Rc<Self>) {
        if let Some(job) = &self.state.borrow().job { job.cancel(); }
        self.cache.clear();
        self.cache.save();
        self.reload();
    }

    // MARK: Showing state

    /// Updates everything that depends on the listing, sizes and the current scan.
    fn refresh(&self) {
        let state = self.state.borrow();
        let auto = self.settings.borrow().auto_calculate;
        let folder = state.folder_state(auto);
        let current = now();

        // Rows
        let known: Vec<i64> = state.entries.iter().filter_map(|e| e.bytes).collect();
        let max_bytes = known.iter().copied().max().unwrap_or(0);
        let share_base = state.total.map(|t| t.bytes).unwrap_or_else(|| known.iter().sum());
        for (entry, item) in state.entries.iter().zip(&state.items) {
            let label = folder.size_label_with(entry, format_bytes);
            let (fraction, percent) = match entry.bytes {
                Some(bytes) => (
                    if max_bytes > 0 { (bytes as f64 / max_bytes as f64).clamp(0.0, 1.0) } else { -1.0 },
                    if share_base > 0 { format!("{:.1}%", bytes as f64 / share_base as f64 * 100.0) } else { String::new() },
                ),
                None => (-1.0, String::new()),
            };
            let tooltip = match (entry.sized_at, entry.not_counted.and_then(|c| c.label())) {
                (Some(at), _) => format!("Calculated {}", format_age(at, current)),
                (None, Some((_, why))) => why.to_string(),
                (None, None) => String::new(),
            };
            item.show(&label, &percent, fraction, entry.bytes.is_none(), &tooltip);
        }

        // Folder header
        match state.total {
            Some(total) => {
                self.w.total_label.set_label(&format_bytes(total.bytes));
                self.w.total_label.set_tooltip_text(Some(&format!("Total size, calculated {}", format_age(total.at, current))));
                self.w.title.set_subtitle(&format_bytes(total.bytes));
            }
            None => {
                self.w.total_label.set_label("");
                self.w.title.set_subtitle("");
            }
        }
        self.w.total_label.set_visible(state.total.is_some());
        match state.volume {
            Some(volume) => {
                let used = (volume.total - volume.available) as f64 / volume.total as f64;
                self.w.volume_label.set_label(&format!("{} available of {}", format_bytes(volume.available), format_bytes(volume.total)));
                self.w.volume_bar.set_fraction(used.clamp(0.0, 1.0));
                if used > 0.9 { self.w.volume_bar.add_css_class("warning") } else { self.w.volume_bar.remove_css_class("warning") }
                self.w.volume_box.set_visible(true);
            }
            None => self.w.volume_box.set_visible(false),
        }

        // Content
        let page = if let Some(error) = &state.load_error {
            self.w.error_page.set_description(Some(&glib::markup_escape_text(error)));
            "error"
        } else if state.loading {
            "loading"
        } else if state.entries.is_empty() {
            "empty"
        } else {
            "table"
        };
        self.w.stack.set_visible_child_name(page);

        // Status bar
        let active = state.job_is_active();
        self.w.spinner.set_visible(active);
        self.w.spinner.set_spinning(active);
        let text = folder.status_text();
        let failed = state.snapshot.as_ref().is_some_and(|j| j.path == state.path && matches!(j.status, ScanStatus::Failed(_)));
        if failed { self.w.status_label.add_css_class("error") } else { self.w.status_label.remove_css_class("error") }
        self.w.status_label.set_label(&text);
        self.w.status_label.set_tooltip_text(Some(&text));
        self.w.hint_label.set_visible(state.load_error.is_none() && folder.shows_access_hint(false));
        let count = state.entries.len();
        self.w.count_label.set_label(&format!("{} item{}", diskscout::status::group_digits(count as u64), if count == 1 { "" } else { "s" }));

        // Calculate button
        let covers = folder.job_covers_here();
        let missing = folder.has_missing_sizes();
        let has_folders = state.entries.iter().any(|e| e.kind == EntryKind::Folder);
        let label = if covers { "Stop" } else if missing { "Calculate Sizes" } else { "Recalculate" };
        self.w.scan_button.set_label(label);
        self.w.scan_button.set_tooltip_text(Some(if covers { "Stop calculating" } else { "Calculate the size of every folder here" }));
        self.w.scan_icon.set_icon_name(if covers { "media-playback-stop-symbolic" } else { "accessories-calculator-symbolic" });
        self.w.scan_icon.set_tooltip_text(Some(label));
        self.w.scan_icon.update_property(&[gtk::accessible::Property::Label(label)]);
        if covers || !missing { self.w.scan_button.remove_css_class("suggested-action") } else { self.w.scan_button.add_css_class("suggested-action") }
        drop(state);
        self.set_enabled("calculate", has_folders || covers);
        self.set_enabled("recalculate", has_folders);
        self.update_actions();
    }

    fn update_actions(&self) {
        let selected = self.selected();
        let single_folder = matches!(selected.as_slice(), [e] if e.kind == EntryKind::Folder);
        self.set_enabled("open-selected", selected.len() == 1);
        self.set_enabled("calculate-selected", single_folder);
        self.set_enabled("show-in-files", !selected.is_empty());
        self.set_enabled("copy-paths", !selected.is_empty());
    }

    fn show_context_menu(&self, x: i32, y: i32) {
        let selected = self.selected();
        if selected.is_empty() { return; }
        let menu = gio::Menu::new();
        if let [entry] = selected.as_slice() {
            let section = gio::Menu::new();
            let is_folder = entry.kind == EntryKind::Folder;
            section.append(Some(if is_folder { "Open" } else { "Open with Default App" }), Some("win.open-selected"));
            if is_folder {
                section.append(Some(&format!("Calculate Size of “{}”", entry.name)), Some("win.calculate-selected"));
            }
            menu.append_section(None, &section);
        }
        let section = gio::Menu::new();
        section.append(Some("Show in Files"), Some("win.show-in-files"));
        section.append(Some(if selected.len() == 1 { "Copy Path" } else { "Copy Paths" }), Some("win.copy-paths"));
        menu.append_section(None, &section);
        self.w.context_menu.set_menu_model(Some(&menu));
        self.w.context_menu.set_pointing_to(Some(&gdk::Rectangle::new(x, y, 1, 1)));
        self.w.context_menu.popup();
    }

    fn show_in_files(&self, entries: &[Entry]) {
        match entries {
            [] => {}
            [entry] => gtk::FileLauncher::new(Some(&gio::File::for_path(&entry.path)))
                .open_containing_folder(Some(&self.window), gio::Cancellable::NONE, |result| {
                    if let Err(error) = result { eprintln!("Couldn't show the item in Files: {error}"); }
                }),
            _ => {
                // The FileManager1 interface selects several items in one window.
                let uris: Vec<String> = entries.iter().map(|e| gio::File::for_path(&e.path).uri().to_string()).collect();
                let Ok(bus) = gio::bus_get_sync(gio::BusType::Session, gio::Cancellable::NONE) else { return };
                bus.call(
                    Some("org.freedesktop.FileManager1"), "/org/freedesktop/FileManager1",
                    "org.freedesktop.FileManager1", "ShowItems", Some(&(uris, "").to_variant()),
                    None, gio::DBusCallFlags::NONE, -1, gio::Cancellable::NONE,
                    |result| { if let Err(error) = result { eprintln!("Couldn't show the items in Files: {error}"); } },
                );
            }
        }
    }

    fn copy_paths(&self, entries: &[Entry]) {
        if entries.is_empty() { return; }
        let text: Vec<String> = entries.iter().map(|e| e.path.to_string_lossy().into_owned()).collect();
        self.window.clipboard().set_text(&text.join("\n"));
    }

    /// Stops the scan and saves what's remembered, before the app quits.
    pub fn shutdown(&self) {
        if let Some(job) = &self.state.borrow().job { job.cancel(); }
        self.cache.save();
    }
}
