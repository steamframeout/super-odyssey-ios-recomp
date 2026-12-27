// iPhone Duo's fold, for display.m: UIView.ReservedRegion is a Swift type. The region of the "division" kind is active only
// while the phone is partly folded; flat or closed there is none.
import UIKit

@_cdecl("ios_fold_region")
public func iosFoldRegion(_ view: UnsafeRawPointer, _ out: UnsafeMutablePointer<Double>) {
    guard #available(iOS 27.1, *) else { return }
    let v = Unmanaged<UIView>.fromOpaque(view).takeUnretainedValue()
    let f: CGRect = MainActor.assumeIsolated { v.reservedRegions(kind: .division).first { $0.isActive }?.frame ?? .zero }
    out[0] = Double(f.minX)
    out[1] = Double(f.minY)
    out[2] = Double(f.width)
    out[3] = Double(f.height)
}
