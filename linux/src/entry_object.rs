//! One table row: a folder listing entry plus the labels that change while sizes are calculated.

use std::cell::{Cell, RefCell};

use gtk::glib;
use gtk::glib::prelude::*;
use gtk::glib::subclass::prelude::*;

use diskscout::listing::Entry;

mod imp {
    use super::*;

    #[derive(Default, glib::Properties)]
    #[properties(wrapper_type = super::EntryObject)]
    pub struct EntryObject {
        pub entry: RefCell<Option<Entry>>,
        #[property(get, set)]
        size_label: RefCell<String>,
        #[property(get, set)]
        percent: RefCell<String>,
        /// Share of the largest item, for the size bar; negative hides the bar.
        #[property(get, set, minimum = -1.0, maximum = 1.0, default = -1.0)]
        fraction: Cell<f64>,
        /// Size labels for folders without a size are shown dimmed.
        #[property(get, set)]
        dim: Cell<bool>,
        #[property(get, set)]
        size_tooltip: RefCell<String>,
    }

    #[glib::object_subclass]
    impl ObjectSubclass for EntryObject {
        const NAME: &'static str = "DiskScoutEntry";
        type Type = super::EntryObject;
    }

    #[glib::derived_properties]
    impl ObjectImpl for EntryObject {}
}

glib::wrapper! {
    pub struct EntryObject(ObjectSubclass<imp::EntryObject>);
}

impl EntryObject {
    pub fn new(entry: Entry) -> Self {
        let object: Self = glib::Object::builder().property("fraction", -1.0).build();
        object.imp().entry.replace(Some(entry));
        object
    }

    pub fn entry(&self) -> Entry {
        self.imp().entry.borrow().clone().expect("entry is set at creation")
    }

    pub fn with_entry<T>(&self, f: impl FnOnce(&Entry) -> T) -> T {
        f(self.imp().entry.borrow().as_ref().expect("entry is set at creation"))
    }

    /// Updates the remembered size; returns true when it changed.
    pub fn set_size(&self, bytes: Option<i64>, sized_at: Option<f64>) -> bool {
        let mut slot = self.imp().entry.borrow_mut();
        let entry = slot.as_mut().expect("entry is set at creation");
        if entry.bytes == bytes && entry.sized_at == sized_at { return false; }
        entry.bytes = bytes;
        entry.sized_at = sized_at;
        true
    }

    /// Sets the changing labels, notifying only what actually changed.
    pub fn show(&self, size_label: &str, percent: &str, fraction: f64, dim: bool, size_tooltip: &str) {
        if self.size_label() != size_label { self.set_size_label(size_label); }
        if self.percent() != percent { self.set_percent(percent); }
        if self.fraction() != fraction { self.set_fraction(fraction); }
        if self.dim() != dim { self.set_dim(dim); }
        if self.size_tooltip() != size_tooltip { self.set_size_tooltip(size_tooltip); }
    }
}
