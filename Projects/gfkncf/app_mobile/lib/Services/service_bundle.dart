import 'package:app_mobile/Core/Api/api_client.dart';
import 'package:app_mobile/Core/Api/cdn_asset_loader.dart';
import 'package:app_mobile/Core/Api/fallback_ridespec_api.dart';
import 'package:app_mobile/Core/Api/http_ridespec_api.dart';
import 'package:app_mobile/Core/Api/mock_ridespec_api.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/configurator_service_interface.dart';
import 'package:app_mobile/Services/Interface/garage_service_interface.dart';
import 'package:app_mobile/Services/Interface/home_service_interface.dart';
import 'package:app_mobile/Services/Interface/orders_service_interface.dart';
import 'package:app_mobile/Services/Interface/profile_service_interface.dart';
import 'package:app_mobile/Services/configurator_service.dart';
import 'package:app_mobile/Services/garage_service.dart';
import 'package:app_mobile/Services/home_service.dart';
import 'package:app_mobile/Services/orders_service.dart';
import 'package:app_mobile/Services/profile_service.dart';

class RideSpecServiceBundle {
  RideSpecServiceBundle({
    required this.homeService,
    required this.configuratorService,
    required this.garageService,
    required this.ordersService,
    required this.profileService,
  });

  final HomeServiceInterface homeService;
  final ConfiguratorServiceInterface configuratorService;
  final GarageServiceInterface garageService;
  final OrdersServiceInterface ordersService;
  final ProfileServiceInterface profileService;

  factory RideSpecServiceBundle.mock() {
    return _buildBundle(MockRideSpecApi());
  }

  factory RideSpecServiceBundle.live({String? baseUrl}) {
    final remoteApi = HttpRideSpecApi(
      client: ApiClient(
        baseUrl:
            baseUrl ??
            const String.fromEnvironment(
              'RIDESPEC_API_BASE_URL',
              defaultValue: 'http://127.0.0.1:9501/api',
            ),
      ),
    );

    return _buildBundle(
      FallbackRideSpecApi(primary: remoteApi, fallback: MockRideSpecApi()),
    );
  }

  static RideSpecServiceBundle _buildBundle(RideSpecApiInterface api) {
    final assetLoader = CdnAssetLoader(
      baseUrl: 'https://cdn.ridespec.local/assets',
    );

    return RideSpecServiceBundle(
      homeService: HomeService(api: api, assetLoader: assetLoader),
      configuratorService: ConfiguratorService(api: api),
      garageService: GarageService(api: api),
      ordersService: OrdersService(api: api),
      profileService: ProfileService(api: api),
    );
  }
}
