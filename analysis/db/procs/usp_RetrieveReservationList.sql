-- ===========================================================
-- Title		:	usp_RetrieveReservationList
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2012-06-18
-- Description	:	¿¹¾à ¸ñ·ÏÀ» Á¶È¸
-- ===========================================================
CREATE PROCEDURE dbo.usp_RetrieveReservationList
(
	@PCID	BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@PCID, -1) <= 0	)
			RAISERROR(N'invalid parameter, pcId:0x%I64X', 16, @ERR_FAILURE, @PCID);
		
		BEGIN
			SELECT	1	ServiceType,		-- Sale
					SaleID,
					SaleID	ServiceID
			FROM	dbo.Sale
			WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
			WHERE	SaleStatus	= 1			-- ¿¹¾à Áß
			AND		SellerPCID	= @PCID
			UNION ALL
			SELECT	2	ServiceType,		-- Bid
					SaleID,
					BidID	ServiceID
			FROM	dbo.Bid
			WITH	(READUNCOMMITTED, INDEX(IX_Bid_BidStatus_BidderPCID))
			WHERE	BidStatus	= 1			-- ¿¹¾à Áß
			AND		BidderPCID	= @PCID
			UNION ALL
			SELECT	3	ServiceType,		-- Purchase
					SaleID,
					PurchaseID	ServiceID
			FROM	dbo.Purchase
			WITH	(READUNCOMMITTED, INDEX(IX_Purchase_PurchaseStatus_PurchaserPCID))
			WHERE	PurchaseStatus	= 1		-- ¿¹¾à Áß
			AND		PurchaserPCID	= @PCID;
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
