mod entry_object;
mod window;

use std::sync::Arc;

use adw::prelude::*;
use gtk::{gio, glib};

use diskscout::cache::SizeCache;
use diskscout::settings::Settings;

const APP_ID: &str = "za.co.hbit.DiskScout";
const SIGINT: i32 = 2;
const SIGTERM: i32 = 15;

const CSS: &str = "
.size-bar trough, .size-bar progress { min-height: 4px; border-radius: 2px; }
.volume-bar trough, .volume-bar progress { min-height: 6px; border-radius: 3px; }
.volume-bar.warning progress { background-color: @warning_color; }
.crumb { padding: 2px 6px; min-height: 0; font-size: smaller; }
.crumb.current { font-weight: bold; }
";

const SHORTCUTS: &str = r#"<?xml version="1.0" encoding="UTF-8"?>
<interface>
  <object class="GtkShortcutsWindow" id="shortcuts">
    <property name="modal">True</property>
    <child>
      <object class="GtkShortcutsSection">
        <property name="section-name">shortcuts</property>
        <child>
          <object class="GtkShortcutsGroup">
            <property name="title">Go</property>
            <child><object class="GtkShortcutsShortcut"><property name="title">Back</property><property name="accelerator">&lt;Alt&gt;Left</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Forward</property><property name="accelerator">&lt;Alt&gt;Right</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Enclosing folder</property><property name="accelerator">&lt;Alt&gt;Up</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Home</property><property name="accelerator">&lt;Alt&gt;Home</property></object></child>
            <child><object class="GtkShortcutsShortcut" id="computer"><property name="title">Computer</property><property name="accelerator">&lt;Ctrl&gt;&lt;Shift&gt;C</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Refresh</property><property name="accelerator">&lt;Ctrl&gt;R F5</property></object></child>
          </object>
        </child>
        <child>
          <object class="GtkShortcutsGroup">
            <property name="title">Sizes</property>
            <child><object class="GtkShortcutsShortcut"><property name="title">Calculate or stop</property><property name="accelerator">&lt;Ctrl&gt;K</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Recalculate everything here</property><property name="accelerator">&lt;Ctrl&gt;&lt;Shift&gt;K</property></object></child>
          </object>
        </child>
        <child>
          <object class="GtkShortcutsGroup">
            <property name="title">Selected items</property>
            <child><object class="GtkShortcutsShortcut"><property name="title">Open</property><property name="accelerator">Return</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Copy path</property><property name="accelerator">&lt;Ctrl&gt;C</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Show in Files</property><property name="accelerator">&lt;Ctrl&gt;&lt;Alt&gt;O</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Menu</property><property name="accelerator">&lt;Shift&gt;F10</property></object></child>
          </object>
        </child>
        <child>
          <object class="GtkShortcutsGroup">
            <property name="title">General</property>
            <child><object class="GtkShortcutsShortcut"><property name="title">Main menu</property><property name="accelerator">F10</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Keyboard shortcuts</property><property name="accelerator">&lt;Ctrl&gt;question</property></object></child>
            <child><object class="GtkShortcutsShortcut"><property name="title">Quit</property><property name="accelerator">&lt;Ctrl&gt;Q</property></object></child>
          </object>
        </child>
      </object>
    </child>
  </object>
</interface>
"#;

fn main() -> glib::ExitCode {
    let app = adw::Application::builder()
        .application_id(APP_ID)
        .flags(gio::ApplicationFlags::NON_UNIQUE)
        .build();
    let cache = Arc::new(SizeCache::new(SizeCache::default_file()));

    app.connect_startup(|_| {
        gtk::Window::set_default_icon_name(APP_ID);
        let provider = gtk::CssProvider::new();
        provider.load_from_string(CSS);
        gtk::style_context_add_provider_for_display(
            &gtk::gdk::Display::default().expect("a display"),
            &provider,
            gtk::STYLE_PROVIDER_PRIORITY_APPLICATION,
        );
    });

    app.connect_activate(glib::clone!(#[strong] cache, move |app| {
        if let Some(window) = app.active_window() {
            window.present();
            return;
        }
        cache.load();
        let window = window::build(app, cache.clone(), Settings::load_from(&Settings::default_file()));
        add_app_actions(app, &window);
        if let Some(width) = std::env::var("DISKSCOUT_SCREENSHOT_WIDTH").ok().and_then(|w| w.parse().ok()) {
            window.window().set_default_size(width, 700);
        }
        window.window().present();
        if let Some(target) = std::env::var_os("DISKSCOUT_SCREENSHOT") {
            screenshot_later(app, window.window().clone(), target.into());
        }
        let shutdown = window.clone();
        app.connect_shutdown(move |_| shutdown.shutdown());
    }));

    // Closing the terminal or a logout still saves what's remembered.
    for signal in [SIGINT, SIGTERM] {
        glib_unix::unix_signal_add_local(signal, glib::clone!(#[weak] app, #[upgrade_or] glib::ControlFlow::Break, move || {
            app.quit();
            glib::ControlFlow::Break
        }));
    }
    app.run()
}

/// For checking the layout during development: `DISKSCOUT_SCREENSHOT=out.png` saves the
/// window as a PNG after a few seconds and quits (GNOME doesn't let scripts take screenshots).
fn screenshot_later(app: &adw::Application, window: adw::ApplicationWindow, target: std::path::PathBuf) {
    let delay = std::env::var("DISKSCOUT_SCREENSHOT_DELAY").ok().and_then(|d| d.parse().ok()).unwrap_or(3);
    glib::timeout_add_seconds_local_once(delay, glib::clone!(#[weak] app, move || {
        let (width, height) = (window.width(), window.height());
        let paintable = gtk::WidgetPaintable::new(Some(&window));
        let snapshot = gtk::Snapshot::new();
        paintable.snapshot(&snapshot, width as f64, height as f64);
        if let (Some(node), Some(renderer)) = (snapshot.to_node(), window.renderer()) {
            let texture = renderer.render_texture(&node, None);
            if let Err(error) = texture.save_to_png(&target) { eprintln!("Couldn't save the screenshot: {error}"); }
        }
        app.quit();
    }));
}

fn add_app_actions(app: &adw::Application, window: &window::DiskScoutWindow) {
    let quit = gio::SimpleAction::new("quit", None);
    quit.connect_activate(glib::clone!(#[weak] app, move |_, _| app.quit()));
    app.add_action(&quit);

    let parent = window.window().clone();
    let shortcuts = gio::SimpleAction::new("shortcuts", None);
    shortcuts.connect_activate(glib::clone!(#[weak] parent, move |_, _| {
        let builder = gtk::Builder::from_string(SHORTCUTS);
        let dialog: gtk::ShortcutsWindow = builder.object("shortcuts").expect("shortcuts window");
        if window::in_flatpak() && let Some(computer) = builder.object::<gtk::ShortcutsShortcut>("computer") {
            computer.set_visible(false);
        }
        dialog.set_transient_for(Some(&parent));
        dialog.present();
    }));
    app.add_action(&shortcuts);

    let about = gio::SimpleAction::new("about", None);
    about.connect_activate(glib::clone!(#[weak] parent, move |_, _| {
        adw::AboutDialog::builder()
            .application_name("Disk Scout")
            .application_icon(APP_ID)
            .version(env!("CARGO_PKG_VERSION"))
            .comments("Find the large files and folders using your disk space. \
Disk Scout only reads: it never deletes, moves or uploads anything.")
            .build()
            .present(Some(&parent));
    }));
    app.add_action(&about);

    let accels: &[(&str, &[&str])] = &[
        ("win.back", &["<Alt>Left", "<Ctrl>bracketleft"]),
        ("win.forward", &["<Alt>Right", "<Ctrl>bracketright"]),
        ("win.up", &["<Alt>Up", "<Ctrl>Up"]),
        ("win.home", &["<Alt>Home"]),
        ("win.computer", &["<Ctrl><Shift>c"]),
        ("win.refresh", &["<Ctrl>r", "F5"]),
        ("win.calculate", &["<Ctrl>k"]),
        ("win.recalculate", &["<Ctrl><Shift>k"]),
        ("win.copy-paths", &["<Ctrl>c"]),
        ("win.show-in-files", &["<Ctrl><Alt>o"]),
        ("app.shortcuts", &["<Ctrl>question"]),
        ("app.quit", &["<Ctrl>q"]),
    ];
    for (action, keys) in accels {
        app.set_accels_for_action(action, keys);
    }
}
