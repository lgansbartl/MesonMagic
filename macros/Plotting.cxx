// Plotting.cxx
// Plots of the ExtractSignal and CorrectSignal outputs, using MyPlot
// (include/Plotting_Class2.h) for a consistent style.
//
// Usage:
//
//   Latest run:
//     root -l -b -q 'macros/Plotting.cxx+("output/pp136_PCMDalitzEE/latest/config.json", "Pi0", "extract")'
//     root -l -b -q 'macros/Plotting.cxx+("output/pp136_PCMDalitzEE/latest/config.json", "Pi0", "correct")'
//
//   Specific run:
//     root -l -b -q 'macros/Plotting.cxx+("output/pp136_PCMDalitzEE/2026-12-18_1650/config.json", "Pi0", "extract")'
//     root -l -b -q 'macros/Plotting.cxx+("output/pp136_PCMDalitzEE/2026-12-18_1650/config.json", "Pi0", "correct")'
//
//
// mode "extract": invariant-mass distributions per pT bin (data, MC rec., MC true), overview grids and
//                 peak parameters / raw yields vs. pT
// mode "correct": efficiency, secondary fraction, corrected spectrum, data / MC, MC closure,
//                 systematic variations
//
// Output: <outputDir>/plots/<meson>/*.<format>
//         (multi-page PDFs for "pdf")
//
// Note:
//   The "latest" symlink is updated only when a new timestamped run is created.
//   Re-running an older run does not change which run is marked as "latest".

#include "../include/Common.h"
#include "../include/Config.h"
#include "../include/Plotting_Class2.h"

#include <TCanvas.h>
#include <TF1.h>
#include <TFile.h>
#include <TH1D.h>
#include <TKey.h>
#include <TLine.h>
#include <TPad.h>
#include <TParameter.h>
#include <TStyle.h>
#include <TSystem.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace nmfw;

namespace
{

/// Multi-page PDF
struct Book {
  TCanvas* c = nullptr;
  std::string file;
  bool open = false;
  Book(TCanvas* can, const std::string& f) : c(can), file(f) {}
  void Add()
  {
    if (!open) {
      c->Print((file + "[").c_str());
      open = true;
    }
    c->Print(file.c_str());
  }
  void Close()
  {
    if (open) {
      c->Print((file + "]").c_str());
    }
  }
};

template <typename T>
T* Get(TFile* f, const std::string& path)
{
  if (!f) {
    return nullptr;
  }
  auto* o = dynamic_cast<T*>(f->Get(path.c_str()));
  if constexpr (std::is_base_of_v<TH1, T>) {
    if (o) {
      o->SetDirectory(nullptr);
    }
  }
  return o;
}

std::unique_ptr<TFile> OpenIfExists(const std::string& path)
{
  if (gSystem->AccessPathName(path.c_str())) {
    std::cout << "[Plotting] " << path << " not found, skipped" << std::endl;
    return nullptr;
  }
  return std::unique_ptr<TFile>(TFile::Open(path.c_str()));
}

/// pT-bin directories of a Reco/ or True/ folder, sorted
std::vector<std::string> PtBinDirs(TFile* f, const std::string& folder)
{
  std::vector<std::string> out;
  auto* d = f ? f->GetDirectory(folder.c_str()) : nullptr;
  if (!d) {
    return out;
  }
  for (auto* k : *d->GetListOfKeys()) {
    const std::string n = k->GetName();
    if (n.rfind("PtBin_", 0) == 0) {
      out.push_back(n);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string PtLabel(const std::string& dir)
{
  // PtBin_<i>_<lo>_<hi>
  const auto p1 = dir.find('_', 6);
  const auto p2 = dir.find('_', p1 + 1);
  return dir.substr(p1 + 1, p2 - p1 - 1) + " < #it{p}_{T} < " + dir.substr(p2 + 1) + " GeV/#it{c}";
}

double MaxInRange(const TH1* h, double lo, double hi)
{
  double m = -1e30;
  for (int b = h->FindFixBin(lo); b <= h->FindFixBin(hi); ++b) {
    m = std::max(m, h->GetBinContent(b) + h->GetBinError(b));
  }
  return m;
}
double MinInRange(const TH1* h, double lo, double hi)
{
  double m = 1e30;
  for (int b = h->FindFixBin(lo); b <= h->FindFixBin(hi); ++b) {
    m = std::min(m, h->GetBinContent(b) - h->GetBinError(b));
  }
  return m;
}

class Plotter
{
 public:
  Plotter(const AnalysisConfig& c, const MesonSettings& m, const std::string& fmt) : cfg(c), meson(m), format(fmt)
  {
    outDir = cfg.outputDir + "/plots/" + meson.name;
    gSystem->mkdir(outDir.c_str(), true);
    gStyle->SetOptStat(0);
    gStyle->SetOptTitle(0);
    massTitle = "#it{m}_{" + cfg.pairLabel + "} (GeV/#it{c}^{2})";
  }

  std::string Header(const std::string& extra = "") const
  {
    std::string s = "ALICE work in progress;" + cfg.collisionSystem + ";" + meson.latex + " #rightarrow " + cfg.pairLabel + " (" + cfg.pairType + ")";
    if (!extra.empty()) {
      s += ";" + extra;
    }
    return s;
  }

  std::string FileName(const std::string& base) const { return outDir + "/" + base + "." + format; }

  // ------------------------------------------------------------------------------------------
  // invariant mass per pT bin: same event + scaled background (top), signal + fit (bottom)
  // ------------------------------------------------------------------------------------------
  void InvMassPerBin(TFile* f, const std::string& tag)
  {
    const auto dirs = PtBinDirs(f, "Reco");
    if (dirs.empty()) {
      return;
    }
    const std::string reg = meson.background.normRegions.front().name;
    auto* c = new TCanvas(("cInvMass_" + tag).c_str(), "", 1000, 1400);
    Book book(c, FileName("InvMass_" + tag));
    for (const auto& d : dirs) {
      const std::string base = "Reco/" + d + "/";
      auto* hSame = Get<TH1D>(f, base + "hSame");
      auto* hBack = Get<TH1D>(f, base + "hBackground_" + reg);
      auto* hSig = Get<TH1D>(f, base + "hSignal_" + reg);
      auto* fSig = Get<TF1>(f, base + "fSignal_" + reg);
      auto* fRes = Get<TF1>(f, base + "fSignal_" + reg + "_residual");
      auto* hTempl = Get<TH1D>(f, base + "hTemplateScaled_" + reg);
      if (!hSame || !hBack || !hSig) {
        continue;
      }
      // same/mixed ratio with the scaling function (sideband method only) in a middle pad
      auto* hRatio = Get<TH1D>(f, base + "hRatioSameMixed");
      auto* fScale = Get<TF1>(f, base + "fBackgroundScale_" + reg);
      const bool withRatio = hRatio && fScale;

      c->Clear();
      auto* pTop = new TPad("pTop", "", 0., withRatio ? 0.58 : 0.5, 1., 1.);
      auto* pBot = new TPad("pBot", "", 0., 0., 1., withRatio ? 0.4 : 0.5);
      plot.GetCanvas(pTop, 0.1, 0.12, 0.03, 0.05);
      pTop->SetTopMargin(0.05);
      plot.GetCanvas(pBot, 0.12, 0.12, 0.03, 0.05);
      pTop->Draw();
      pBot->Draw();
      if (withRatio) {
        auto* pMid = new TPad("pMid", "", 0., 0.4, 1., 0.58);
        plot.GetCanvas(pMid, 0.22, 0.12, 0.03, 0.05);
        pMid->Draw();
        DrawScaleRatio(pMid, hRatio, fScale);
      }

      for (auto* h : {hSame, hBack, hSig}) {
        h->GetXaxis()->SetRangeUser(meson.massMin, meson.massMax);
      }
      hSame->GetYaxis()->SetRangeUser(0., 1.25 * MaxInRange(hSame, meson.massMin, meson.massMax));
      plot.DrawHist(pTop, hSame, massTitle + ";Counts", "leg:Same event;Draw:pe", kBlack, 20, 1.);
      plot.DrawHist(pTop, hBack, "", "leg:Background (" + reg + ");Draw:hist,same", plot.GetColors(1), 1, 2.);
      if (hTempl) {
        hTempl->Add(hBack);
        plot.DrawHist(pTop, hTempl, "", "leg:Bkg. + scaled MC template;Draw:hist,same", plot.GetColors(2), 1, 2.);
      }
      plot.DrawLatex(0.15, 0.88, Header(PtLabel(d)), false, 0.045, 42, 0.055);
      plot.DrawLegend(0.62, 0.72, 0.95, 0.92, 42, 0.045);

      const double ymax = MaxInRange(hSig, meson.massMin, meson.massMax);
      const double ymin = MinInRange(hSig, meson.massMin, meson.massMax);
      std::cout << "ymin " << ymin << "  " << meson.massMin << "  " << meson.massMax << std::endl;
      hSig->GetYaxis()->SetRangeUser(std::min(0., 1.2 * ymin), 1.35 * ymax);
      plot.DrawHist(pBot, hSig, massTitle + ";Counts", "leg:Same event #minus bkg.;Draw:pe", kBlack, 20, 1.);
      if (fSig) {
        fSig->SetRange(meson.fit.fitMin, meson.fit.fitMax);
        plot.DrawHist(pBot, fSig, "", "leg:Fit (" + meson.fit.function + ");Draw:same", plot.GetColors(0), 1, 2.);
      }
      if (fRes) {
        plot.DrawHist(pBot, fRes, "", "leg:Residual bkg.;Draw:same", kGray + 2, 2, 2.);
      }
      // integration window
      auto* hLow = Get<TH1D>(f, "Reco/hIntegrationLow");
      auto* hHigh = Get<TH1D>(f, "Reco/hIntegrationHigh");
      if (hLow && hHigh) {
        const int ib = std::stoi(d.substr(6, 2)) + 1;
        const double lo = hLow->GetBinContent(ib), hi = hHigh->GetBinContent(ib);
        if (hi > lo) {
          pBot->cd();
          plot.DrawLine(lo, std::min(0., 1.2 * ymin), lo, 0.8 * ymax, 2, 2, kGray + 1);
          plot.DrawLine(hi, std::min(0., 1.2 * ymin), hi, 0.8 * ymax, 2, 2, kGray + 1);
        }
      }
      plot.DrawLine(meson.massMin, 0., meson.massMax, 0., 3, 1, kGray + 2);
      plot.DrawLegend(0.62, 0.72, 0.95, 0.92, 42, 0.045);
      book.Add();
    }
    book.Close();
    delete c;
  }

  // ------------------------------------------------------------------------------------------
  // ratio same/mixed event with the background scaling function and the normalisation intervals
  // ------------------------------------------------------------------------------------------
  void DrawScaleRatio(TPad* pad, TH1D* hRatio, TF1* fScale)
  {
    const auto& region = meson.background.normRegions.front();
    hRatio->GetXaxis()->SetRangeUser(meson.massMin, meson.massMax);
    // y range from the ratio inside the normalisation intervals
    double lo = 1e30, hi = -1e30;
    for (const auto& [a, b] : region.intervals) {
      for (int bin = hRatio->FindFixBin(a + kEdgeTolerance); bin <= hRatio->FindFixBin(b - kEdgeTolerance); ++bin) {
        if (hRatio->GetBinContent(bin) > 0.) {
          lo = std::min(lo, hRatio->GetBinContent(bin));
          hi = std::max(hi, hRatio->GetBinContent(bin));
        }
      }
    }
    if (hi > lo) {
      const double d = hi - lo;
      hRatio->GetYaxis()->SetRangeUser(std::max(0., lo - 0.5 * d), hi + 0.8 * d);
    }
    hRatio->GetYaxis()->SetNdivisions(505);
    plot.DrawHist(pad, hRatio, massTitle + ";same / mixed", "leg:Same / mixed event;Draw:pe", kBlack, 20, 1., 42, 0.1, 1., 0.5);
    fScale->SetRange(meson.massMin, meson.massMax);
    plot.DrawHist(pad, fScale, "", "leg:Scaling (" + region.scaling + ", " + region.name + ");Draw:same", plot.GetColors(1), 1, 2.);
    const double y1 = hRatio->GetMinimum();
    const double y2 = hRatio->GetMaximum();
    for (const auto& [a, b] : region.intervals) {
      plot.DrawLine(a, y1, a, y2, 3, 1, kGray + 1);
      plot.DrawLine(b, y1, b, y2, 3, 1, kGray + 1);
    }
    plot.DrawLegend(0.55, 0.65, 0.95, 0.95, 42, 0.09);
  }

  // ------------------------------------------------------------------------------------------
  // overview grid of all pT bins (signal + fit, or MC true + fit)
  // ------------------------------------------------------------------------------------------
  void Overview(TFile* f, const std::string& folder, const std::string& tag)
  {
    const auto dirs = PtBinDirs(f, folder);
    if (dirs.empty()) {
      return;
    }
    const std::string reg = meson.background.normRegions.front().name;
    const int ncol = 4;
    const int nrow = (static_cast<int>(dirs.size()) + ncol - 1) / ncol;
    auto* c = new TCanvas(("cOverview_" + folder + tag).c_str(), "", 1600, 400 * nrow);
    c->Divide(ncol, nrow, 0.001, 0.001);
    for (size_t i = 0; i < dirs.size(); ++i) {
      const std::string base = folder + "/" + dirs[i] + "/";
      const bool isTrue = folder == "True";
      auto* h = Get<TH1D>(f, base + (isTrue ? "hTrue_Primary" : "hSignal_" + reg));
      auto* fit = Get<TF1>(f, base + (isTrue ? "fTrue_Primary" : "fSignal_" + reg));
      if (!h) {
        continue;
      }
      auto* pad = static_cast<TPad*>(c->cd(i + 1));
      plot.GetCanvas(pad, 0.14, 0.14, 0.03, 0.05);
      h->GetXaxis()->SetRangeUser(meson.massMin, meson.massMax);
      const double ymax = MaxInRange(h, meson.massMin, meson.massMax);
      const double ymin = MinInRange(h, meson.massMin, meson.massMax);
      h->GetYaxis()->SetRangeUser(std::min(0., 1.2 * ymin), 1.3 * ymax);
      plot.DrawHist(pad, h, massTitle + ";Counts", "Draw:pe", kBlack, 20, 1., 42, 0.06);
      if (fit) {
        fit->SetRange(meson.fit.fitMin, meson.fit.fitMax);
        plot.DrawHist(pad, fit, "", "Draw:same", plot.GetColors(0), 1, 2.);
      }
      plot.DrawLatex(0.95, 0.88, PtLabel(dirs[i]), true, 0.06, 42, 0.06);
    }
    c->cd(0);
    c->SaveAs(FileName("Overview" + folder + "_" + tag).c_str());
    delete c;
  }

  // ------------------------------------------------------------------------------------------
  // overlay of several histograms vs. pT
  // ------------------------------------------------------------------------------------------
  struct Entry {
    TH1* h;
    std::string label;
  };
  void VsPt(Book& book, std::vector<Entry> entries, const std::string& yTitle, const std::string& opts = "",
            double ymin = 0., double ymax = 0., double refLine = -1e30, const std::string& extra = "")
  {
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry& e) { return e.h == nullptr; }), entries.end());
    if (entries.empty()) {
      return;
    }
    TCanvas* c = book.c;
    c->Clear();
    plot.GetCanvas(c, 0.12, 0.14, 0.03, 0.03);
    c->SetTopMargin(0.05);
    const bool logy = opts.find("logy") != std::string::npos;
    const bool logx = opts.find("logx") != std::string::npos;
    if (ymin == ymax) {
      double lo = 1e30, hi = -1e30;
      for (auto& e : entries) {
        for (int b = 1; b <= e.h->GetNbinsX(); ++b) {
          const double v = e.h->GetBinContent(b);
          if (logy && v <= 0) {
            continue;
          }
          lo = std::min(lo, v - e.h->GetBinError(b));
          hi = std::max(hi, v + e.h->GetBinError(b));
        }
      }
      if (logy) {
        ymin = std::max(lo, hi * 1e-8) * 0.3;
        ymax = hi * 5.;
      } else {
        ymin = lo - 0.1 * std::fabs(hi - lo);
        ymax = hi + 0.45 * std::fabs(hi - lo);
      }
    }
    for (size_t i = 0; i < entries.size(); ++i) {
      auto* h = entries[i].h;
      h->GetYaxis()->SetRangeUser(ymin, ymax);
      std::string cmd = (i == 0 ? opts + ";" : std::string("")) + "leg:" + entries[i].label + ";Draw:pe" + (i == 0 ? "" : ",same");
      plot.DrawHist(c, h, i == 0 ? "pT;" + yTitle : "", cmd, i == 0 ? kBlack : plot.GetColors(i - 1), i == 0 ? 20 : plot.GetMarker(i), 1.5, 42, 0.045, 1.1, 1.4);
    }
    if (refLine > -1e29) {
      plot.DrawLine(entries[0].h->GetXaxis()->GetXmin(), refLine, entries[0].h->GetXaxis()->GetXmax(), refLine, 2, 2, kGray + 1);
    }
    c->SetLogy(logy);
    c->SetLogx(logx);
    plot.DrawLatex(0.18, 0.92, Header(extra), false, 0.035, 42, 0.045);
    plot.DrawLegend(0.6, 0.72, 0.95, 0.93, 42, 0.035);
    book.Add();
  }

  // ------------------------------------------------------------------------------------------
  void PlotExtract()
  {
    auto fData = OpenIfExists(cfg.OutputFile("ExtractSignal", meson.name, "data"));
    auto fMC = OpenIfExists(cfg.OutputFile("ExtractSignal", meson.name, "mc"));
    if (fData) {
      InvMassPerBin(fData.get(), "data");
      Overview(fData.get(), "Reco", "data");
    }
    if (fMC) {
      InvMassPerBin(fMC.get(), "mc");
      Overview(fMC.get(), "Reco", "mc");
      Overview(fMC.get(), "True", "mc");
    }

    auto* c = new TCanvas("cPeak", "", 1000, 900);
    Book book(c, FileName("PeakParameters"));
    auto* fd = fData.get();
    auto* fm = fMC.get();
    VsPt(book, {{Get<TH1D>(fd, "Reco/hRawYieldPerEvent"), "Data"}, {Get<TH1D>(fm, "Reco/hRawYieldPerEvent"), "MC rec."}},
         "#it{N}_{raw}/#it{N}_{ev}", "logy");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hMass"), "Data"}, {Get<TH1D>(fm, "Reco/hMass"), "MC rec."}, {Get<TH1D>(fm, "True/hTrueMass"), "MC true"}},
         "#it{M} (GeV/#it{c}^{2})", "", 0., 0., meson.pdgMass, "dashed line: PDG mass");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hSigma"), "Data"}, {Get<TH1D>(fm, "Reco/hSigma"), "MC rec."}, {Get<TH1D>(fm, "True/hTrueSigma"), "MC true"}},
         "#sigma (GeV/#it{c}^{2})");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hFWHM"), "Data"}, {Get<TH1D>(fm, "Reco/hFWHM"), "MC rec."}, {Get<TH1D>(fm, "True/hTrueFWHM"), "MC true"}},
         "FWHM/2.35 (GeV/#it{c}^{2})");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hLambda"), "Data"}, {Get<TH1D>(fm, "Reco/hLambda"), "MC rec."}, {Get<TH1D>(fm, "True/hTrueLambda"), "MC true"}},
         "#lambda (GeV/#it{c}^{2})");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hSB"), "Data"}, {Get<TH1D>(fm, "Reco/hSB"), "MC rec."}}, "S/B", "logy");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hSignificance"), "Data"}, {Get<TH1D>(fm, "Reco/hSignificance"), "MC rec."}}, "S/#sqrt{S+B}", "logy");
    VsPt(book, {{Get<TH1D>(fd, "Reco/hChi2NDF"), "Data"}, {Get<TH1D>(fm, "Reco/hChi2NDF"), "MC rec."}}, "#chi^{2}/ndf", "", 0., 0., 1.);
    VsPt(book, {{Get<TH1D>(fd, "Reco/hBackgroundScale"), "Data"}, {Get<TH1D>(fm, "Reco/hBackgroundScale"), "MC rec."}}, "background scale factor");
    // MC rec. raw yield vs. true yield (validation of the signal extraction in MC)
    const std::string defVar = meson.background.normRegions.front().name + "_" + meson.windows.front().name;
    auto* hTrueAll = Get<TH1D>(fm, "True/hTrueYield_Primary_" + meson.windows.front().name);
    if (hTrueAll) {
      for (const auto& comp : {"FromWD", "FromHS"}) {
        if (auto* h = Get<TH1D>(fm, std::string("True/hTrueYield_") + comp + "_" + meson.windows.front().name)) {
          hTrueAll->Add(h);
        }
      }
      auto* hRec = Get<TH1D>(fm, "Reco/hRawYield_" + defVar);
      if (hRec) {
        auto* r = static_cast<TH1D*>(hRec->Clone("hRecOverTrue"));
        r->Divide(hTrueAll);
        VsPt(book, {{r, "MC rec. / MC true (prim.+sec.)"}}, "ratio", "", 0.5, 1.5, 1.);
      }
    }
    book.Close();
    delete c;
  }

  // ------------------------------------------------------------------------------------------
  void PlotCorrect()
  {
    auto f = OpenIfExists(cfg.OutputFile("CorrectSignal", meson.name, "results"));
    if (!f) {
      return;
    }
    auto* fc = f.get();
    auto* c = new TCanvas("cCorr", "", 1000, 900);
    Book book(c, FileName("Corrections"));

    std::vector<Entry> eff;
    std::vector<Entry> sec;
    for (const auto& w : meson.windows) {
      eff.push_back({Get<TH1D>(fc, "Efficiency/hEfficiency_" + w.name), "#varepsilon #times A, " + w.name + " window"});
      sec.push_back({Get<TH1D>(fc, "Efficiency/hSecondaryFraction_" + w.name), "#it{f}_{sec}, " + w.name + " window"});
    }
    VsPt(book, eff, "#varepsilon #times #it{A} (incl. BR)", "logy");
    VsPt(book, sec, "#it{N}_{sec}/#it{N}_{all}");
    VsPt(book, {{Get<TH1D>(fc, "hSignalLoss"), "signal loss"}}, "#it{N}_{sel}/#it{N}_{all}", "", 0., 0., 1.);
    VsPt(book, {{Get<TH1D>(fc, "hInvYield"), "Data"}, {Get<TH1D>(fc, "hGeneratedInvYield"), "MC generated"}, {Get<TH1D>(fc, "Closure/hMCRecInvYield"), "MC rec., corrected"}},
         "CY", "logy");
    VsPt(book, {{Get<TH1D>(fc, "hRatioDataToMCGen"), "Data / MC generated"}}, "ratio", "", 0., 0., 1.);
    VsPt(book, {{Get<TH1D>(fc, "Closure/hClosure"), "MC rec. corrected / MC gen."}}, "ratio", "", 0.5, 1.5, 1.);

    // systematic variations
    std::vector<Entry> vars;
    if (auto* d = fc->GetDirectory("Systematics")) {
      for (auto* k : *d->GetListOfKeys()) {
        auto* h = Get<TH1D>(fc, std::string("Systematics/") + k->GetName());
        vars.push_back({h, std::string(k->GetName()).substr(7)});
      }
    }
    // draw in groups to keep the legend readable
    for (size_t i = 0; i < vars.size(); i += 6) {
      std::vector<Entry> group(vars.begin() + i, vars.begin() + std::min(vars.size(), i + 6));
      group.insert(group.begin(), Entry{nullptr, ""});
      // first entry defines axes: use a flat copy of the first variation as reference "default"
      auto* ref = static_cast<TH1D*>(group[1].h->Clone("hDefaultRef"));
      for (int b = 1; b <= ref->GetNbinsX(); ++b) {
        ref->SetBinContent(b, 1.);
        ref->SetBinError(b, 0.);
      }
      group[0] = {ref, "default"};
      VsPt(book, group, "variation / default", "", 0.7, 1.3, 1.);
    }
    book.Close();
    delete c;
  }

  MyPlot plot;

 private:
  const AnalysisConfig& cfg;
  const MesonSettings& meson;
  std::string format;
  std::string outDir;
  std::string massTitle;
};

} // namespace

// =============================================================================================
void Plotting(const char* configPath, const char* mesonName = "Pi0", const char* mode = "extract", const char* format = "pdf")
{
  try {
    TH1::AddDirectory(false);
    gROOT->SetBatch(true);
    const auto cfg = LoadConfig(configPath);
    const auto& meson = cfg.GetMeson(mesonName);
    Plotter p(cfg, meson, format);
    const std::string smode(mode);
    if (smode == "extract") {
      p.PlotExtract();
    } else if (smode == "correct") {
      p.PlotCorrect();
    } else {
      throw std::runtime_error("mode must be 'extract' or 'correct'");
    }
    std::cout << "[Plotting] plots written to " << cfg.outputDir << "/plots/" << meson.name << std::endl;
  } catch (const std::exception& e) {
    std::cerr << "[Plotting] ERROR: " << e.what() << std::endl;
    gSystem->Exit(1);
  }
}
