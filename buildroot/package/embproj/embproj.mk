################################################################################
#
# embproj
#
################################################################################

# The source is the git tag v$(EMBPROJ_VERSION) of the repository.
EMBPROJ_VERSION = 1.0
EMBPROJ_SITE = $(call github,almoggiat,VideDigitos,v$(EMBPROJ_VERSION))
EMBPROJ_DEPENDENCIES = host-pkgconf libcamera libgpiod opencv4

# Used only when local.mk sets EMBPROJ_OVERRIDE_SRCDIR to a local clone.
EMBPROJ_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS = --exclude /build

define EMBPROJ_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) -C $(@D)
endef

define EMBPROJ_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) $(TARGET_CONFIGURE_OPTS) -C $(@D) \
		DESTDIR=$(TARGET_DIR) install
endef

define EMBPROJ_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(EMBPROJ_PKGDIR)/S99embproj \
		$(TARGET_DIR)/etc/init.d/S99embproj
endef

$(eval $(generic-package))
