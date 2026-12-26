// The real scale.cpp on the PC: a made-up load cell, tag scans and answers against the inventory.
// The scale task runs in its own thread, but never at the same time as the test: every vTaskDelay
// hands control back, so that the test decides what lies on the scale and what the user taps.
#include "../../firmware/main/scale.cpp"

#include <condition_variable>
#include <map>
#include <string>
#include <thread>

namespace fake {
core::Inventory inv;
std::map<std::string, int32_t> nvs;
int32_t cal[2] = {};
bool have_cal = false;
int64_t now_us = 1000000;
double grams = 0;        // on the load cell
bool wired = true;
std::vector<events::Kind> events;
int touched = 0;
void (*entry)(void *) = nullptr;

// Hand-over between the test and the task.
std::mutex mu;
std::condition_variable cv;
bool task_turn = false, quit = false;
struct Quit {};
}  // namespace fake

int64_t esp_timer_get_time() { return fake::now_us; }
void vTaskDelay(TickType_t ms)
{
    fake::now_us += static_cast<int64_t>(ms) * 1000;
    std::unique_lock<std::mutex> l(fake::mu);
    fake::task_turn = false;
    fake::cv.notify_all();
    fake::cv.wait(l, [] { return fake::task_turn || fake::quit; });
    if (fake::quit) throw fake::Quit{};
}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *, uint32_t, void *, int, void *, int, uint32_t)
{
    fake::entry = fn;
    return 1;
}
esp_err_t hx711_init(hx711_t *, int, int) { return ESP_OK; }
esp_err_t hx711_read_raw(hx711_t *, int32_t *raw)
{
    static int64_t last = 0;
    if (!fake::wired || fake::now_us - last < 100000) return ESP_FAIL;   // 10 per second
    last = fake::now_us;
    *raw = 50000 + static_cast<int32_t>(fake::grams * 400);
    return ESP_OK;
}

esp_err_t nvs_open(const char *, int, nvs_handle_t *) { return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *out, size_t *len)
{
    if (!fake::have_cal) return ESP_ERR_NVS_NOT_FOUND;
    memcpy(out, fake::cal, *len);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *d, size_t len)
{
    memcpy(fake::cal, d, len);
    fake::have_cal = true;
    return ESP_OK;
}
template <class T> esp_err_t get(const char *key, T *v)
{
    const auto it = fake::nvs.find(key);
    if (it == fake::nvs.end()) return ESP_ERR_NVS_NOT_FOUND;
    *v = static_cast<T>(it->second);
    return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t, const char *k, uint8_t *v) { return get(k, v); }
esp_err_t nvs_get_i32(nvs_handle_t, const char *k, int32_t *v) { return get(k, v); }
esp_err_t nvs_set_u8(nvs_handle_t, const char *k, uint8_t v) { fake::nvs[k] = v; return ESP_OK; }
esp_err_t nvs_set_i32(nvs_handle_t, const char *k, int32_t v) { fake::nvs[k] = v; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t, const char *) { fake::have_cal = false; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
void nvs_close(nvs_handle_t) {}

namespace inv {
void read(const std::function<void(const core::Inventory &)> &fn) { fn(fake::inv); }
core::Result update(core::Spool &s, bool undone) { return fake::inv.update(s, 1, undone); }
uint32_t spool_for_tag(const char *uid)
{
    const core::Spool *s = fake::inv.find_by_tag(uid);
    return s != nullptr ? s->id : 0;
}
}  // namespace inv
namespace events { void add(Kind k, const With &) { fake::events.push_back(k); } }
namespace staging { void touch(uint32_t) { fake::touched++; } }

static int g_checks = 0, g_fail = 0;
#define CHECK(x) do { g_checks++; if (!(x)) { g_fail++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

namespace {

// Let the task run for so many seconds of its own time.
void run(double seconds)
{
    const int64_t until = fake::now_us + static_cast<int64_t>(seconds * 1e6);
    while (fake::now_us < until) {
        std::unique_lock<std::mutex> l(fake::mu);
        fake::task_turn = true;
        fake::cv.notify_all();
        fake::cv.wait(l, [] { return !fake::task_turn; });
    }
}
void scan(const char *uid)
{
    state::update([&](state::Common &s) { s.nfc.scans++; s.nfc.present = true; snprintf(s.nfc.uid, sizeof(s.nfc.uid), "%s", uid); });
}
void tag_gone() { state::update([](state::Common &s) { s.nfc.present = false; }); }
state::Scale sc() { return state::read([](const state::Common &s) { return s.scale; }); }
const core::Spool &spool(uint32_t id) { return *fake::inv.find(id); }
void print(uint32_t id, float g)
{
    core::Spool s = spool(id);
    s.add_usage(g);
    CHECK(fake::inv.update(s, 1) == core::Result::Ok);
}
void put_on(double g) { fake::grams = g; run(3); }
void take_off() { fake::grams = 0; run(3); }

uint32_t add(const char *tag, int32_t gross, int32_t empty)
{
    core::Spool s;
    strcpy(s.material, "PLA");
    strcpy(s.brand, "Muster");
    snprintf(s.tag, sizeof(s.tag), "%s", tag);
    s.label_g = 1000;
    s.gross_g = gross;
    s.empty_g = empty;
    CHECK(fake::inv.add(s, 1) == core::Result::Ok);
    return s.id;
}

}  // namespace

int main()
{
    const uint32_t a = add("04aa0001", 900, 200), b = add("04aa0002", 1100, 200), fresh = add("04aa0003", core::kUnknown, core::kUnknown);
    scale::start();
    std::thread task([] { try { fake::entry(nullptr); } catch (const fake::Quit &) {} });
    CHECK(sc().margin_g == 15 && sc().bag_g == 0);
    run(3);

    // Calibrate: empty, then 1000 g
    CHECK(sc().connected && !sc().calibrated && scale::cal_zero());
    fake::grams = 1000;
    run(3);
    CHECK(scale::cal_ref(1000) == nullptr);
    run(1);
    CHECK(sc().calibrated && std::lround(sc().grams) == 1000);
    take_off();

    // 1. Fits: saved by itself; undo brings back weight and consumption
    print(a, 64);                                                  // 836 g expected
    scan("04aa0001");
    put_on(810);
    CHECK(spool(a).gross_g == 810 && spool(a).used_dg == 0 && sc().last_spool == a && sc().capture_seq == 1);
    CHECK(sc().last_before == 636 && sc().last_rest == 610 && sc().can_undo && sc().ask == 0);
    print(a, 10);                                                  // printed meanwhile: stays booked
    CHECK(scale::undo() && spool(a).gross_g == 900 && spool(a).used_dg == 740 && sc().undone && !sc().can_undo);
    CHECK(!scale::undo() && !scale::in_bag());
    CHECK(fake::events.back() == events::Kind::WeighUndone);
    take_off();
    CHECK(sc().target == 0);                                       // done: the next spool needs a new scan
    tag_gone();

    // 2. Too heavy: nothing is saved, not even after a long time
    scan("04aa0001");
    put_on(874);                                                   // 826 g expected
    CHECK(sc().ask == 2 && sc().ask_spool == a && sc().ask_g == 874 && sc().ask_expected == 826);
    run(30);
    CHECK(spool(a).gross_g == 900 && spool(a).used_dg == 740 && sc().ask == 2);
    // Taken off, unpacked, put on again: fits now
    take_off();
    CHECK(sc().ask == 0 && sc().target == a);
    put_on(830);
    CHECK(spool(a).gross_g == 830 && sc().ask == 0 && sc().capture_seq == 2);
    // Scanned again while it is on the scale: undo still leads to the weight before
    scan("04aa0001");
    run(3);
    CHECK(sc().capture_seq == 3 && scale::undo() && spool(a).gross_g == 900 && spool(a).used_dg == 740);
    take_off();
    tag_gone();

    // 3. Bag: as an answer, and subtracted afterwards
    CHECK(scale::set_options(38, 15) && sc().bag_g == 38);
    scan("04aa0001");
    put_on(868);
    CHECK(sc().ask == 2 && scale::answer(scale::Answer::Bag));
    CHECK(spool(a).gross_g == 830 && sc().last_bag && sc().ask == 0 && !scale::in_bag() && !scale::answer(scale::Answer::Save));
    run(5);
    CHECK(spool(a).gross_g == 830 && sc().ask == 0);               // the same weight is not asked about again
    scan("04aa0001");
    run(3);
    CHECK(spool(a).gross_g == 830 && sc().ask == 0);
    take_off();
    CHECK(sc().target == 0);
    tag_gone();
    scan("04aa0003");                                              // new, full spool in a bag
    put_on(1238);
    // The user's other spools weigh 200 g: 38 g more could be an opened spool on a heavier core, so ask
    CHECK(spool(fresh).gross_g == 1238 && spool(fresh).empty_g == core::kUnknown && sc().last_empty == 0);
    CHECK(sc().first_full == 238 && sc().first_usual == 200 && !sc().first_est && sc().ask == 0);
    CHECK(scale::in_bag() && spool(fresh).gross_g == 1200 && spool(fresh).empty_g == 200 && sc().last_empty == 200);
    CHECK(sc().first_full == 0 && sc().first_usual == 0 && !scale::first(scale::First::Full));   // both say the same: not asked
    CHECK(scale::undo() && spool(fresh).gross_g == core::kUnknown && spool(fresh).empty_g == core::kUnknown);
    take_off();
    tag_gone();

    // 4. Too light, then straightened: saved without a tap
    scan("04aa0002");
    put_on(80);
    CHECK(sc().ask == 1 && spool(b).gross_g == 1100);
    CHECK(scale::answer(scale::Answer::Drop) && sc().ask == 0 && sc().target == b);
    put_on(1050);
    CHECK(spool(b).gross_g == 1050);
    take_off();
    tag_gone();

    // 5. The wrong spool: a different one is chosen by hand while the first tag is still on the reader
    scan("04aa0002");
    put_on(1085);
    CHECK(sc().ask == 2 && scale::answer(scale::Answer::Other));
    run(3);
    CHECK(sc().target == 0 && spool(b).gross_g == 1050);
    scale::weigh_now(fresh);
    run(2);
    CHECK(spool(fresh).gross_g == 1085 && spool(b).gross_g == 1050 && sc().last_spool == fresh);
    take_off();
    CHECK(sc().target == 0);
    tag_gone();

    // 6. Saved all the same; and never asked if switched off
    scan("04aa0002");
    put_on(1085);
    CHECK(sc().ask == 2 && scale::answer(scale::Answer::Save) && spool(b).gross_g == 1085);
    take_off();
    CHECK(sc().target == 0);
    tag_gone();
    CHECK(scale::set_options(0, 0));
    scan("04aa0002");
    put_on(1400);
    CHECK(sc().ask == 0 && spool(b).gross_g == 1400);
    // Changed in the browser since: undo does not touch it
    core::Spool edited = spool(b);
    edited.gross_g = 700;
    CHECK(fake::inv.update(edited, 1) == core::Result::Ok && !scale::undo() && spool(b).gross_g == 700 && !sc().can_undo);
    take_off();
    tag_gone();

    // 7. Automatic saving switched off: neither saved nor asked
    CHECK(scale::set_options(38, 15));
    scale::set_auto_capture(false);
    scan("04aa0002");
    put_on(1000);
    CHECK(sc().ask == 0 && spool(b).gross_g == 700);
    take_off();
    tag_gone();
    scale::set_auto_capture(true);

    // 8. Weighed without an empty weight: the weight is saved at once, the question waits for an answer
    using scale::First;
    const auto weigh = [&](const char *tag, double g) { scan(tag); put_on(g); };
    const auto done = [&] { take_off(); tag_gone(); };
    add("04aa0011", core::kUnknown, core::kUnknown);
    const uint32_t opened = fake::inv.all().back().id;
    weigh("04aa0011", 640);
    CHECK(spool(opened).gross_g == 640 && spool(opened).remaining_g() == core::kUnknown && sc().last_rest == core::kUnknown);
    CHECK(sc().first_full == 0 && sc().first_usual == 200);        // certainly opened: only the usual value
    CHECK(!scale::first(First::Full) && sc().first_usual == 200);
    done();
    CHECK(sc().first_usual == 200);                                // stays after taking it off
    const uint32_t seq = sc().capture_seq;
    CHECK(scale::first(First::Usual) && spool(opened).empty_g == 200 && spool(opened).gross_g == 640 && sc().last_rest == 440);
    CHECK(sc().last_empty == 200 && sc().first_usual == 0 && sc().capture_seq == seq && !scale::first(First::Later));
    CHECK(scale::undo() && spool(opened).gross_g == core::kUnknown && spool(opened).empty_g == core::kUnknown);   // takes back both
    weigh("04aa0011", 640);
    CHECK(scale::undo() && sc().first_usual == 0 && !scale::first(First::Usual));   // no weight, no question
    done();
    weigh("04aa0011", 640);
    CHECK(scale::first(First::Later) && spool(opened).empty_g == core::kUnknown && spool(opened).gross_g == 640 && sc().can_undo);
    done();
    weigh("04aa0011", 630);                                        // the next weighing asks again
    CHECK(sc().first_usual == 200 && spool(opened).gross_g == 630);
    core::Spool web = spool(opened);
    web.empty_g = 171;                                             // entered in the browser meanwhile: stays
    CHECK(fake::inv.update(web, 1) == core::Result::Ok && !scale::first(First::Usual) && spool(opened).empty_g == 171 && sc().first_usual == 0);
    done();
    // A brand without a known empty weight; the answer "new" beats the estimate of another spool
    const auto brand = [&](uint32_t id, const char *name) {
        core::Spool s = spool(id);
        strcpy(s.brand, name);
        CHECK(fake::inv.update(s, 1) == core::Result::Ok);
    };
    add("04aa0012", core::kUnknown, core::kUnknown);
    const uint32_t first = fake::inv.all().back().id;
    brand(first, "Neuland");
    weigh("04aa0012", 612);
    CHECK(sc().first_full == 0 && sc().first_usual == 0 && spool(first).gross_g == 612);   // nothing to choose from
    done();
    core::Spool guess = spool(first);
    guess.empty_g = 190;
    guess.empty_est = true;
    CHECK(fake::inv.update(guess, 1) == core::Result::Ok);
    add("04aa0013", core::kUnknown, core::kUnknown);
    const uint32_t second = fake::inv.all().back().id;
    brand(second, "Neuland");
    weigh("04aa0013", 1185);
    CHECK(sc().first_full == 185 && sc().first_usual == 190 && sc().first_est);
    CHECK(scale::first(First::Usual) && spool(second).empty_g == 190 && spool(second).empty_est);
    CHECK(scale::undo() && !spool(second).empty_est);
    done();
    weigh("04aa0013", 1185);
    CHECK(scale::first(First::Full) && spool(second).empty_g == 185 && !spool(second).empty_est && sc().last_rest == 1000);
    done();
    put_on(0);
    take_off();
    tag_gone();

    // 10. Only the tag scanned last counts: after an unknown one, or that of a location, the spool before it gets nothing.
    for (const char *next : {"04aa0099", "04ee0001"}) {
        core::Spool was = spool(b);
        scan("04aa0002");
        run(1);
        CHECK(sc().target == b);
        tag_gone();
        scan(next);
        run(1);
        CHECK(sc().target == 0);
        put_on(780);
        run(5);
        CHECK(sc().ask == 0 && spool(b).gross_g == was.gross_g && spool(b).used_dg == was.used_dg);
        // Added as a new spool meanwhile, the weight belongs to that one.
        if (next[2] == 'a') {
            const uint32_t added = add("04aa0099", core::kUnknown, 200);
            scale::set_target_here(added);
            run(3);
            CHECK(spool(added).gross_g == 780 && spool(b).gross_g == was.gross_g);
        }
        done();
    }

    // 11. A second spool is held to the reader while the first one is still on the scale.
    const uint32_t one = add("04aa0021", 1000, 200), two = add("04aa0022", 1100, 200);
    weigh("04aa0021", 690);
    CHECK(spool(one).gross_g == 690 && sc().booked == one);
    tag_gone();
    scan("04aa0022");
    run(20);
    CHECK(sc().target == two && sc().booked == one && spool(two).gross_g == 1100 && sc().ask == 0 && sc().last_spool == one);
    take_off();
    CHECK(sc().booked == 0 && sc().target == two);                 // now it is its turn
    put_on(1090);
    CHECK(spool(two).gross_g == 1090 && spool(one).gross_g == 690 && sc().booked == two);
    done();
    // The first one was the wrong spool: taken back, the weight goes to the one scanned next, without lifting it.
    weigh("04aa0021", 680);
    CHECK(spool(one).gross_g == 680 && scale::undo() && spool(one).gross_g == 690);
    tag_gone();
    scan("04aa0022");
    run(5);
    CHECK(sc().last_spool == two || sc().ask_spool == two);
    CHECK(scale::answer(scale::Answer::Save) || spool(two).gross_g == 680);
    CHECK(spool(two).gross_g == 680);
    done();
    // "Weigh" in the list names the spool by hand: it counts at once.
    weigh("04aa0021", 685);
    CHECK(sc().booked == one);
    tag_gone();
    scale::weigh_now(two);
    run(5);
    CHECK(sc().last_spool == two || sc().ask_spool == two);
    if (sc().ask != 0) CHECK(scale::answer(scale::Answer::Drop));
    done();
    // Saved for the same spool again while it lies there: as before.
    weigh("04aa0021", 684);
    scan("04aa0021");
    run(3);
    CHECK(spool(one).gross_g == 684 && sc().booked == one);
    done();
    CHECK(sc().booked == 0 && sc().target == 0);

    // 9. Unplugged while a question is open, and again and again: loose contact
    scan("04aa0002");
    put_on(1000);
    CHECK(sc().ask == 2);
    for (int i = 0; i < 3; i++) {
        fake::wired = false;
        run(4);
        CHECK(!sc().connected && sc().ask == 0);
        fake::wired = true;
        run(4);
    }
    CHECK(sc().connected && sc().finding == static_cast<uint8_t>(core::health::Finding::ScaleLoose));
    CHECK(fake::nvs["bag"] == 38 && fake::nvs["margin"] == 15);

    {
        std::lock_guard<std::mutex> l(fake::mu);
        fake::quit = true;
    }
    fake::cv.notify_all();
    task.join();
    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
